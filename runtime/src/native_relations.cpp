// The "Relations" page (native_relations.h): what the save says of the cartridge's tree, the sheet of a player who has
// not joined yet, and the story's event that brings them. Its rules are relations_rules.h, what it shares with the other
// pages native_game.h.
//
// What the screen does was read in its overlays, 31 of IE1 and 36 of IE2. docs/features/NATIVE-SCREENS.md.
#include <ntr/native_relations.h>

#include <algorithm>
#include <cstring>

#include "game_text.h"
#include "native_game.h"
#include "relations_rules.h"

namespace ntr {

#ifdef NTR_NATIVE_SCREENS

using namespace native;

namespace {

constexpr uint32_t kScene = 0x87, kRecruiting = 0x85;  // the menu that opens it
constexpr uint32_t kMark = kept_mark(kScene, 1);       // the version goes up when relations::Page changes

// From save_data: the gates gone through and the links open, one bit each, the node last chosen, the wireless matches.
constexpr uint32_t kGates = kIe1 ? 0x9CC : 0x9D4, kLinks = kGates + 8, kLast = kIe1 ? 0x9F2 : 0x9FA, kMatches = kIe1 ? 0x4CC : 0x4D0;
constexpr uint32_t kComing = per_game(0x020C4BA2u, 0x020C4574u);  // u16: who was asked to join and has not yet
constexpr uint32_t kEvents = per_game(0x020D9ED8u, 0x020D97B8u), kFlags = per_game(0x020D4280u, 0x020D3B60u);
constexpr uint32_t kAskedFlag = 0x6A, kMenuFlag = kIe1 ? 0x35 : 0x66;  // who joins; IE1: as the screen closes, IE2: as it is left

namespace code {
using namespace native::code;
constexpr uint32_t kMembers = per_game(0x02078D84u, 0x0207A090u);     // (tables, side, uids written, how many at most, 0)
constexpr uint32_t kTeamLevel = per_game(0x0206B4B8u, 0x0206C2A8u);   // (tables, side)
constexpr uint32_t kSetFriendship = per_game(0x02076868u, 0x02077AF8u);
constexpr uint32_t kVariable = per_game(0x02052618u, 0x020527DCu);    // (events, number): where it is
constexpr uint32_t kEndEvent = per_game(0x020526ECu, 0x020528B0u);    // (events, 10, 1)
constexpr uint32_t kStartEvent = per_game(0x02052628u, 0x020527ECu);  // (events, 10, 1, its number, 0)
constexpr uint32_t kJoinEvent = per_game(0x0211752Cu, 0x02118E0Cu);   // (tables, uid): its number
constexpr uint32_t kSetFlag = per_game(0x0209B7B0u, 0x0209E684u);     // (flags, number, value)
constexpr uint32_t kIsThere = per_game(0x0207AF84u, 0x0207C568u);     // (tables, side, uid)
constexpr uint32_t kPutThere = per_game(0x0207B00Cu, 0x0207C5F0u);    // (tables, side, uid, 0, 0, level, 0); 0: done
constexpr uint32_t kOpenPlayers = per_game(0x01FFED6Cu, 0x01FFE978u), kOpenLines = per_game(0x0207A78Cu, 0x0207BD5Cu);
constexpr uint32_t kClosePlayers = per_game(0x01FFEDE8u, 0x01FFE9F4u), kCloseLines = per_game(0x0207A820u, 0x0207BE44u);
}  // namespace code

const relations::Tree& tree() {
    static const relations::Tree made = relations::read_tree(native_file("/data_iz/logic/" NTR_LANGUAGE "/jinmyakudata.dat"));
    return made;
}

// The sheet of the chosen player, worked out by the game: outside its memory, made again when it is not theirs.
struct Sheet {
    int node = -1;
    TeamView view;
} g_sheet;

bool wanted() { return !tree().nodes.empty(); }
void forget() { g_sheet = {}; }

bool saved_bit(uint32_t bits, int number) { return rd8(save_data() + bits + uint32_t(number) / 8) >> (number % 8) & 1; }
void save_bit(uint32_t bits, int number) {
    const uint32_t at = save_data() + bits + uint32_t(number) / 8;
    wr8(at, uint8_t(rd8(at) | 1 << (number % 8)));
}

// What the cartridge's screen does as it opens.
void open_page(const Game& game, relations::Page& p) {
    const relations::Tree& t = tree();
    p = {};
    p.mark = kMark;
    p.friendship = int32_t(state().friendship());
    p.coming = rd16(kComing);

    const uint32_t side = game(code::kSide, {});
    int element[5] = {};
    constexpr uint32_t kMost = 100;
    const uint32_t members = std::min(game(code::kMembers, {tables(), side, kScratch, kMost, 0}), kMost);
    std::vector<uint16_t> club;
    for (uint32_t i = 0; i < members; i++) club.push_back(rd16(kScratch + 2 * i));
    for (const uint16_t uid : club)
        if (const uint32_t entry = uid ? entry_by_uid(game, uid) : 0)
            if (const uint8_t of = rd8(entry + 0x5Au); of < 5) element[of]++;

    const int level = int(game(code::kTeamLevel, {tables(), side}));
    const int story = int(rd32(game(code::kVariable, {kEvents, 0x25})));
    auto joined = [](int uid) { return state().has_joined(uint32_t(unit_of(uid))); };
    auto holds = [&](const relations::Node& n) {
        switch (n.kind) {
            case relations::kFriendship: return n.value <= uint32_t(p.friendship);
            case relations::kTeamLevel: return n.value <= level;
            case relations::kFire: return n.value <= element[3];
            case relations::kMoney: return n.value <= state().money();
            case relations::kWind: return n.value <= element[1];
            case relations::kWood: return n.value <= element[2];
            case relations::kEarth: return n.value <= element[4];
            case relations::kNothing: return true;
            case relations::kWireless: return n.value <= rd32(save_data() + kMatches);
            default: return n.kind >= relations::kStory ? n.value <= story : n.kind >= relations::kPlayer && joined(n.value);
        }
    };
    int gates = 0;
    for (int i = 0; i < int(t.nodes.size()); i++) {
        const relations::Node& n = t.nodes[size_t(i)];
        const bool met = holds(n);
        relations::set_bit(p.met, i, met);
        if (n.uid) {
            relations::set_bit(p.joined, i, joined(n.uid));
            relations::set_bit(p.member, i, std::find(club.begin(), club.end(), n.uid) != club.end());
        } else {
            if (met) save_bit(kGates, gates);
            relations::set_bit(p.joined, i, saved_bit(kGates, gates++));
        }
    }
    for (int i = 0; i < int(t.links.size()); i++) relations::set_bit(p.open, i, saved_bit(kLinks, i));
    relations::open_links(t, p);
    for (int i = 0; i < int(t.links.size()); i++)
        if (relations::bit(p.open, i)) save_bit(kLinks, i);
    if (const int last = rd8(save_data() + kLast); last < int(t.nodes.size())) p.node = int16_t(last), p.last = uint8_t(last);
}

// As the cartridge does to show who has not joined: they are put on the other side for as long as they are read.
void read_player(const Game& game, const relations::Page& p) {
    g_sheet = {};
    g_sheet.node = p.node;
    const relations::Node& n = tree().nodes[size_t(p.node)];
    if (!n.uid || relations::state_of(tree(), p, p.node) == RelationsNode::State::Far) return;
    constexpr uint32_t kOther = 1, kTheirs = 0x8000;
    const bool ours = game(code::kIsThere, {tables(), 0, n.uid}) != 0;
    if (!ours) {
        game(code::kOpenPlayers, {tables()}), game(code::kOpenLines, {tables(), 0});
        const bool put = game(code::kPutThere, {tables(), kOther, n.uid, 0, 0, n.level, 0}) == 0;
        game(code::kClosePlayers, {tables()}), game(code::kCloseLines, {tables()});
        if (!put) return;
    }
    TeamView& v = g_sheet.view;
    if (const uint32_t entry = entry_by_uid(game, ours ? n.uid : n.uid | kTheirs)) {
        ask_levels(game, 0);  // the place of another one shown before: their techniques are not theirs
        ask_levels(game, entry);
        int16_t stats[8];
        read_stats(game, entry, stats);
        read_sheet(entry, v);
        v.chosen.level = stats[0];
        std::copy(stats + 1, stats + 8, v.stats);
        v.ready = true;
        ask_levels(game, 0);
    }
    if (!ours) game(code::kLeaveClub, {tables(), kOther, n.uid, 1});
}

void recruit(const Game& game, const relations::Page& p) {
    const relations::Node& n = tree().nodes[size_t(p.node)];
    const uint16_t uid = n.uid & 0xFFF;
    game(code::kSetFriendship, {tables(), uint32_t(p.friendship - n.cost)});
    const uint32_t event = game(code::kJoinEvent, {tables(), n.uid});
    game(code::kEndEvent, {kEvents, 10, 1});
    game(code::kStartEvent, {kEvents, 10, 1, event, 0});
    game(code::kSetFlag, {kFlags, kAskedFlag, uid});
    wr16(kComing, uid);
}

void close_page(const Game& game, relations::Page& p) {
    wr8(save_data() + kLast, p.last);
    if (kIe1 || !p.recruited) game(code::kSetFlag, {kFlags, kMenuFlag, 0});
    p.mark = 0;
    store_kept(p);
    g_sheet = {};
    leave_page(game, kScene, kIe1 && !p.recruited ? kRecruiting : 0, true);
}

void frame(const Game& game, const PageInput& in) {
    const relations::Tree& t = tree();
    relations::Page p = load_kept<relations::Page>();
    if (p.mark != kMark) open_page(game, p), g_sheet = {};
    p.node = int16_t(std::clamp<int>(p.node, 0, int(t.nodes.size()) - 1));
    p.frames = int16_t(std::clamp(p.frames + 1, 0, 100));
    if (p.leaving) {
        if (p.leaving < 0 || p.leaving > kFadeFrames) p.leaving = kFadeFrames;
        if (--p.leaving == 0) {
            close_page(game, p);
            return;
        }
    } else if (p.frames >= kFadeFrames) {
        const relations::Result r = in.area >= 0 ? relations::click(t, p, in.area) : relations::press(t, p, in.pressed, in.repeated);
        sound(game, uint32_t(r.sound));
        if (r.recruit) recruit(game, p);
        if (r.leave) {
            p.leaving = kFadeFrames;
            fade_out(game);
        }
    }
    if (g_sheet.node != p.node && !p.leaving) read_player(game, p);
    store_kept(p);
}

void off(const Game&) {}  // nothing waits

// What the cartridge says of a node, with its own words.
std::string words_of(const relations::Node& n, RelationsNode::State at) {
    auto letters = [](const std::string& text) { return game_text(reinterpret_cast<const uint8_t*>(text.data()), text.size()); };
    if (at == RelationsNode::State::Free && !n.uid) return letters(n.passed);
    for (const auto& [kind, text] : tree().asks) {
        if (kind != n.kind) continue;
        std::string out = letters(text);
        if (const size_t hole = out.find("%s"); hole != std::string::npos) out.replace(hole, 2, std::to_string(n.value));
        return out;
    }
    return {};
}

}  // namespace

const Page native::kRelationsPage = {kScene, wanted, frame, forget, off};

bool native_relations_view(RelationsView& v) {
    if (!page_shown(kScene)) return false;
    v = {};
    v.theme = theme_on();
    v.dark = 1;
    const relations::Tree& t = tree();
    relations::Page p = load_kept<relations::Page>();
    if (p.mark != kMark || t.nodes.empty()) return true;
    p.node = int16_t(std::clamp<int>(p.node, 0, int(t.nodes.size()) - 1));
    v.ready = true;
    v.dark = darkness(p.frames, p.leaving);
    v.whole = p.whole != 0;
    v.node = p.node, v.free = relations::free_players(t, p);
    v.friendship = p.friendship;
    v.note = RelationsView::Note(p.note);
    v.asking = p.asking != 0, v.yes = p.yes != 0;
    for (size_t i = 0; i < t.links.size(); i++) v.links.push_back({t.links[i].first, t.links[i].second, relations::bit(p.open, int(i))});

    int unpacked = 0;  // faces drawn for the first time: a few in each picture
    const uint32_t shirt = state().shirt(0).line;
    const relations::Node& chosen = t.nodes[size_t(p.node)];
    for (int i = 0; i < int(t.nodes.size()); i++) {
        const relations::Node& n = t.nodes[size_t(i)];
        RelationsNode out;
        out.state = relations::state_of(t, p, i);
        out.x = n.x, out.y = n.y, out.gate = !n.uid;
        out.back = n.uid && relations::bit(p.joined, i) && !relations::bit(p.member, i);
        const bool waits_for_player = out.gate && n.kind >= relations::kPlayer && n.kind < relations::kStory;
        int uid = out.gate ? waits_for_player ? n.value : 0 : n.uid;
        if (waits_for_player && out.state == RelationsNode::State::Waiting && words_of(n, out.state).find("???") != std::string::npos) uid = 0;  // the cartridge does not say who yet
        if (uid && out.state != RelationsNode::State::Far && (i == p.node || (!v.whole && relations::near_view(chosen, n))))
            if (const std::optional<Line> unit = cartridge_unit(unit_of(uid))) unpacked += unit_player(*unit, shirt, out.who, unpacked < 3 || i == p.node);
        v.nodes.push_back(std::move(out));
    }
    const RelationsNode& here = v.nodes[size_t(p.node)];
    v.can = relations::can_join(t, p, p.node);
    v.cost = chosen.cost;
    if (here.state != RelationsNode::State::Far) v.says = words_of(chosen, here.state);
    if (chosen.uid && here.state != RelationsNode::State::Far && g_sheet.node == p.node && g_sheet.view.ready) {
        const int level = g_sheet.view.chosen.level;
        v.sheet = g_sheet.view;
        v.sheet.chosen = here.who, v.sheet.chosen.level = level;
        v.known = true;
    }
    return true;
}

#else

bool native_relations_view(RelationsView&) { return false; }

#endif

}  // namespace ntr
