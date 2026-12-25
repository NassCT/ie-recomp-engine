// The guest of the station, the pure part (ntr/station_guest.h). Offsets: runtime/game/layout/ie1.tsv and ie2.tsv.
#include <ntr/station_guest.h>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <iterator>

#include "../game/letters.h"
#include "../game/save_file.h"

namespace ntr::station {

namespace {

constexpr uint32_t kRecord = 0x70, kRecords = 100, kPlaces = 16, kEleven = 11;
constexpr uint32_t kUnits = 2400, kUnitBase = 96, kUnitStat = 80, kLevels = 98;
// Of a record.
constexpr uint32_t kXp = 0x00, kUid = 0x04, kVoice = 0x0E, kBoots = 0x10, kFp = 0x34, kTp = 0x36, kTechniques = 0x38;
constexpr uint32_t kLevel = 0x4A, kClub = 0x4B, kSpot = 0x57, kRank = 0x58, kFlags = 0x5A, kWalk = 0x5D, kUsed = 0x60, kGrowth = 0x61;
constexpr uint16_t kKeptOut = 0x20 | 0x40 | 0x80 | 0x100;  // of the flags: may not be put in the team (team_rules.h)
constexpr uint16_t kPlainBoots = 151;
// Of the summary and the team.
constexpr uint32_t kSumLevel = 0x55, kSumPlaces = 0x56, kSumMembers = 0x57, kSumFaces = 0x98;
constexpr uint32_t kCaptain = 0x2E, kLineup = 0x40, kWalkers = 0x80;

struct Layout {
    uint32_t records, team, joined, listed, met;
    uint32_t forms;  // the other form of the players who have two: a record for each pair of unitchange.dat
    uint32_t away;   // IE2's three story players who left for a time
    std::vector<uint16_t> story;                        // who the story brings, one day or another
};
const Layout& layout_of(bool ie2) {
    static const Layout ie1{0x124C, 0x3E0C, 0x728, 0x854, 0x5FC, 0xBBC, 0, {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 1091, 1092, 1097}};
    static const Layout second{0x13F8, 0x3FB8, 0x72C, 0x858, 0x600, 0xBC0, 0x12A8,
                               {1, 2, 3, 5, 10, 11, 12, 229, 1091, 1092, 1097, 2310, 2337, 2338, 2352, 2381, 2404, 2450, 2517}};
    return ie2 ? second : ie1;
}
constexpr uint16_t kAnotherPerson = 378;  // not the same one in the two games

uint16_t u16(const Bytes& d, size_t at) { return uint16_t(d[at] | d[at + 1] << 8); }
uint32_t u32(const Bytes& d, size_t at) { return u16(d, at) | uint32_t(u16(d, at + 2)) << 16; }
void put16(Bytes& d, size_t at, uint32_t v) { d[at] = uint8_t(v), d[at + 1] = uint8_t(v >> 8); }
void put32(Bytes& d, size_t at, uint32_t v) { put16(d, at, v), put16(d, at + 2, v >> 16); }

// A save of the two games with right checksums, and which one.
bool usable(const Bytes& image, bool& ie2) {
    if (image.size() != game::kImageSize || game::image_blank(image) || game::image_health(image) != game::Health::Good) return false;
    const game::SaveLayout* layout = game::image_layout(image);
    if (!layout) return false;
    ie2 = std::memcmp(image.data() + 4, "INAZUMA2_", 9) == 0;
    return ie2 || std::memcmp(image.data() + 4, "INAZUMA_11_EU", 13) == 0;
}

struct Save {
    Bytes& d;
    const Layout& at;
    size_t record(uint32_t i) const { return at.records + kRecord * i; }
    int find(uint16_t uid) const {
        for (uint32_t i = 0; uid && i < kRecords; i++)
            if (u16(d, record(i) + kUid) == uid) return int(i);
        return -1;
    }
    size_t place(uint32_t i) const { return at.team + kLineup + 2 * i; }
    int place_of(uint16_t uid) const {
        for (uint32_t i = 0; uid && i < kPlaces; i++)
            if (u16(d, place(i)) == uid) return int(i);
        return -1;
    }
    uint32_t in_team() const {
        uint32_t n = 0;
        for (uint32_t i = 0; i < kPlaces; i++) n += u16(d, place(i)) != 0;
        return n;
    }
    // The mean of the team's levels, halves rounded up, as the game writes it.
    uint32_t level() const {
        uint32_t sum = 0, n = 0;
        for (uint32_t i = 0; i < kPlaces; i++)
            if (const int r = find(u16(d, place(i))); r >= 0) sum += d[record(uint32_t(r)) + kLevel], n++;
        return n ? (sum + n / 2) / n : 0;
    }
    void summary() {
        if (const uint32_t mean = level()) d[kSumLevel] = uint8_t(mean);
        d[kSumPlaces] = uint8_t(in_team());
        std::copy_n(d.begin() + at.team + kWalkers, 8, d.begin() + kSumFaces);
        game::fix_checksums(d, *game::image_layout(d));
    }
};

}  // namespace

int unit_of(const PlayerTables& t, uint16_t uid) {
    for (uint32_t i = 0; uid && t.ok() && i < kUnits; i++)
        if (u16(t.uid, 2 * i) == uid) return int(i);
    return -1;
}

namespace {

// The pair of unitchange.dat that `uid` is of, -1: he has one form. `other`: his other one.
constexpr uint32_t kPairs = 3;
int pair_of(const PlayerTables& t, uint16_t uid, uint16_t& other) {
    other = 0;
    for (uint32_t i = 0; i < kPairs && 4 * i + 4 <= t.forms.size(); i++) {
        const uint16_t a = u16(t.forms, 4 * i), b = u16(t.forms, 4 * i + 2);
        if (!a || !b || (uid != a && uid != b)) continue;
        other = uid == a ? b : a;
        return int(i);
    }
    return -1;
}

std::string name_of(const Bytes& base, int unit) {
    std::string out;
    for (size_t at = size_t(unit) * kUnitBase, end = at + 32; at < end && base[at]; at++) {
        const uint8_t c = base[at];
        if (c < 0x80) out += char(c);
        else if (c >= 0xA1 && c - 0xA1u < std::size(game::kLetters) && game::kLetters[c - 0xA1]) out += game::kLetters[c - 0xA1];
        else return {};  // a name of the Japanese game: nobody one meets
    }
    return out;
}

bool bit(const Bytes& d, uint32_t at, uint32_t unit) { return d[at + unit / 8] >> (unit % 8) & 1; }
void clear(Bytes& d, uint32_t at, uint32_t unit) { d[at + unit / 8] &= uint8_t(~(1u << (unit % 8))); }

// The record of a player who has just come, as the game makes one when a player is recruited.
bool fresh_record(uint8_t* out, uint16_t uid, uint32_t level, const PlayerTables& t) {
    const int unit = unit_of(t, uid);
    if (unit < 0) return false;
    const size_t base = size_t(unit) * kUnitBase, stat = size_t(unit) * kUnitStat;
    const uint32_t curve = t.base[base + 0x40];
    if (!(t.base[base + 0x55] >> 4) || curve == 0 || curve >= 16) return false;
    level = std::clamp<uint32_t>(level, 1, kLevels + 1);
    Bytes r(kRecord);
    put32(r, kXp, level > 1 ? u32(t.curves, 4 * (kLevels * curve + level - 2)) : 0);
    put16(r, kUid, uid);
    put16(r, kVoice, u16(t.base, base + 0x50));
    put16(r, kBoots, kPlainBoots);
    put16(r, kFp, 999), put16(r, kTp, 999);  // the game brings them down to the player's most
    for (uint32_t i = 0, slot = 0; i < 4; i++) {
        const uint32_t technique = u16(t.stat, stat + 0x2C + 4 * i), learnt = u16(t.stat, stat + 0x2E + 4 * i);
        if (technique && learnt <= level) put16(r, kTechniques + 2 * slot++, technique);
    }
    r[kLevel] = uint8_t(level), r[kClub] = t.base[base + 0x41], r[kUsed] = 1;
    for (uint32_t i = 0; i < 4; i++) r[kGrowth + i] = t.stat[stat + 0x3E + 2 * i];
    std::copy(r.begin(), r.end(), out);
    return true;
}

constexpr char kMagic[] = "ie-recomp-guest 1\n";

}  // namespace

bool PlayerTables::ok() const {
    return base.size() >= kUnits * kUnitBase && stat.size() >= kUnits * kUnitStat && uid.size() >= kUnits * 2 && curves.size() >= 16 * kLevels * 4;
}

std::vector<Candidate> guest_candidates(const Bytes& home, const Bytes& away, const PlayerTables& tables) {
    bool home_ie2 = false, away_ie2 = false;
    std::vector<Candidate> out;
    if (!tables.ok() || !usable(home, home_ie2) || !usable(away, away_ie2) || home_ie2 == away_ie2) return out;
    Bytes h = home, a = away;
    const Save from{h, layout_of(home_ie2)}, to{a, layout_of(away_ie2)};
    if (u16(a, to.record(kRecords - 1) + kUid)) return out;  // the club is full
    std::vector<uint16_t> uids;
    for (uint32_t i = 0; i < kPlaces; i++) uids.push_back(u16(h, from.place(i)));
    for (uint32_t i = 0; i < kRecords; i++) uids.push_back(u16(h, from.record(i) + kUid));
    for (const uint16_t uid : uids) {
        const std::vector<uint16_t>& story = to.at.story;
        uint16_t other = 0;
        pair_of(tables, uid, other);
        if (!uid || uid == kAnotherPerson || from.find(uid) < 0 || to.find(uid) >= 0 || to.find(other) >= 0) continue;
        if (std::any_of(story.begin(), story.end(), [&](uint16_t who) { return who == uid || who == other; })) continue;
        if (std::any_of(out.begin(), out.end(), [&](const Candidate& c) { return c.uid == uid; })) continue;
        const int unit = unit_of(tables, uid);
        if (unit < 0 || !(tables.base[size_t(unit) * kUnitBase + 0x55] >> 4)) continue;
        if (std::string name = name_of(tables.base, unit); !name.empty()) out.push_back({uid, std::move(name)});
    }
    return out;
}

std::string guest_write(const Guest& g) {
    std::string out = kMagic;
    out += std::to_string(g.uid) + " " + g.from + " " + std::to_string(g.without) + "\n";
    out.append(g.with.begin(), g.with.end());
    return out;
}

bool guest_read(const std::string& text, Guest& g) {
    const size_t head = sizeof kMagic - 1;
    const size_t end = text.find('\n', head);
    if (text.compare(0, head, kMagic) != 0 || end == std::string::npos || end - head > 64) return false;
    char from[33] = {};
    unsigned uid = 0;
    unsigned long without = 0;
    if (std::sscanf(text.substr(head, end - head).c_str(), "%5u %32s %10lu", &uid, from, &without) != 3 || !uid || uid > 0xFFFF) return false;
    const size_t rest = text.size() - end - 1;
    if (rest != 0 && rest != game::kImageSize) return false;
    g = {uint16_t(uid), from, uint32_t(without), Bytes(text.begin() + std::ptrdiff_t(end) + 1, text.end())};
    return true;
}

bool guest_fits(const Bytes& image, const Guest& guest) {
    bool ie2 = false, with_ie2 = false;
    if (!usable(image, ie2)) return false;
    if (game::image_checksum(image) == guest.without) return true;
    // Written by a game that was cut before this file, or changed by the save editor.
    constexpr uint32_t kFrames = 0x50, kName = 0x5C, kNameSize = 24;
    return !guest.with.empty() && usable(guest.with, with_ie2) && with_ie2 == ie2 && u32(image, kFrames) >= u32(guest.with, kFrames) &&
           std::equal(image.begin() + kName, image.begin() + kName + kNameSize, guest.with.begin() + kName);
}

Joined guest_join(Bytes& image, const Guest& guest, const PlayerTables& tables) {
    bool ie2 = false, with_ie2 = false;
    if (!usable(image, ie2)) return Joined::No;
    // The save has not changed since: everything is again as it was.
    if (!guest.with.empty() && guest.without == game::image_checksum(image) && usable(guest.with, with_ie2) && with_ie2 == ie2) {
        Bytes with = guest.with;
        uint16_t other = 0;
        pair_of(tables, guest.uid, other);
        const Save was{with, layout_of(ie2)};
        if (was.find(guest.uid) >= 0 || was.find(other) >= 0) {
            image = std::move(with);
            return Joined::Back;
        }
    }
    Save save{image, layout_of(ie2)};
    uint16_t other = 0;
    const int pair = pair_of(tables, guest.uid, other);
    if (!tables.ok() || save.find(guest.uid) >= 0 || save.find(other) >= 0) return Joined::No;
    for (uint32_t i = 0; save.at.away && i < 3; i++)
        if (u16(image, save.at.away + kRecord * i + kUid) == guest.uid) return Joined::No;
    uint32_t free = 0;
    while (free < kRecords && u16(image, save.record(free) + kUid)) free++;
    if (free == kRecords || !fresh_record(image.data() + save.record(free), guest.uid, save.level(), tables)) return Joined::No;
    if (pair >= 0) fresh_record(image.data() + save.at.forms + kRecord * uint32_t(pair), other, save.level(), tables);
    // On the bench when the team has a free place there: in IE1 the reserve only comes to play at one place of the story.
    uint32_t place = 0, rank = 0;
    while (place < kPlaces && u16(image, save.place(place))) place++;
    if (place < kPlaces) {
        for (uint32_t i = 0; i < kRecords; i++) rank = std::max<uint32_t>(rank, image[save.record(i) + kRank]);
        put16(image, save.place(place), guest.uid);
        image[save.record(free) + kSpot] = uint8_t(place + 1), image[save.record(free) + kRank] = uint8_t(rank + 1);
    }
    image[kSumMembers]++;
    save.summary();
    return Joined::New;
}

bool guest_leave(Bytes& image, const Bytes& before, uint16_t guest, const PlayerTables& tables) {
    bool ie2 = false, before_ie2 = false;
    if (!usable(image, ie2)) return false;
    Save save{image, layout_of(ie2)};
    uint16_t second = 0;
    const int pair = pair_of(tables, guest, second);
    const uint16_t uid = save.find(guest) < 0 ? second : guest;  // the form he is in
    const int found = save.find(uid);
    if (found < 0) return false;
    const uint32_t his = uint32_t(found);
    const int place = save.place_of(uid);

    // Whose place he had: one of the team before him who is in the reserve now, then one of the reserve when the team would
    // have less players than it had (eleven at most), then one of the bench for a place of the eleven that was not free.
    uint16_t other = 0;
    if (place >= 0) {
        Bytes old = before;
        const auto may_come = [&](uint16_t who) {
            const int r = who == uid ? -1 : save.find(who);
            return r >= 0 && save.place_of(who) < 0 && !(u16(image, save.record(uint32_t(r)) + kFlags) & kKeptOut);
        };
        uint32_t enough = kEleven;
        bool was_free = false;
        if (usable(old, before_ie2) && before_ie2 == ie2) {
            const Save was{old, layout_of(ie2)};
            enough = std::min(enough, was.in_team());
            was_free = !u16(old, was.place(uint32_t(place)));
            for (uint32_t i = 0; i < kPlaces && !other; i++)
                if (const uint16_t who = u16(old, was.place(i)); may_come(who)) other = who;
        }
        for (uint32_t i = 0; i < kRecords && !other && save.in_team() - 1 < enough; i++)
            if (const uint16_t who = u16(image, save.record(i) + kUid); may_come(who)) other = who;
        if (!other && !was_free && uint32_t(place) < kEleven) {
            for (uint32_t i = kPlaces; i-- > kEleven && !other;) other = u16(image, save.place(i));
        }
    }

    const size_t record = save.record(his);
    const uint8_t spot = image[record + kSpot], rank = image[record + kRank], walk = image[record + kWalk];
    uint32_t gone = his;  // the record that is taken away
    if (place >= 0) put16(image, save.place(uint32_t(place)), 0);
    uint8_t hole = spot;  // the place left free at the end of the team
    if (other) {
        const uint32_t r = uint32_t(save.find(other));
        const size_t theirs = save.record(r);
        if (const int bench = save.place_of(other); bench >= 0) {  // from the bench: only the spot changes
            put16(image, save.place(uint32_t(bench)), 0);
            hole = image[theirs + kSpot];
        } else {  // from the reserve: the rank, the spot, the walk and the place in the list
            hole = 0;
            image[theirs + kRank] = rank, image[theirs + kWalk] = walk;
            std::copy_n(image.begin() + std::ptrdiff_t(theirs), kRecord, image.begin() + std::ptrdiff_t(record));
            gone = r;
        }
        image[(gone == r ? record : theirs) + kSpot] = spot;
        put16(image, save.place(uint32_t(place)), other);
    }
    const auto first = image.begin() + std::ptrdiff_t(save.record(0)), end = first + kRecord * kRecords;
    std::copy(first + kRecord * (gone + 1), end, first + kRecord * gone);
    std::fill(end - kRecord, end, uint8_t(0));

    // Nobody took his rank, his walk or a place of the bench: the next ones move up.
    const bool rank_free = gone == his && rank;
    for (uint32_t i = 0; i < kRecords; i++) {
        const size_t r = save.record(i);
        if (!u16(image, r + kUid)) break;
        if (rank_free && image[r + kRank] > rank) image[r + kRank]--;
        if (hole > kEleven && image[r + kSpot] > hole) image[r + kSpot]--;
    }
    if (hole > kEleven && hole <= kPlaces) {
        for (uint32_t i = hole - 1u; i + 1 < kPlaces; i++) put16(image, save.place(i), u16(image, save.place(i + 1)));
        put16(image, save.place(kPlaces - 1), 0);
    }
    uint16_t walker = gone == his ? 0 : other;
    if (walk && !walker) {  // one of the team who does not walk yet
        for (uint32_t i = 0; i < kRecords && !walker; i++) {
            const size_t r = save.record(i);
            if (u16(image, r + kUid) && image[r + kRank] && !image[r + kWalk]) walker = u16(image, r + kUid), image[r + kWalk] = walk;
        }
    }
    for (uint32_t i = 0; i < 4; i++)
        if (const size_t at = save.at.team + kWalkers + 2 * i; u16(image, at) == uid) put16(image, at, walker);
    if (const size_t captain = save.at.team + kCaptain; u16(image, captain) == uid) {
        const bool was = usable(before, before_ie2) && before_ie2 == ie2 && save.place_of(u16(before, captain)) >= 0;
        uint16_t first_one = 0;
        for (uint32_t i = 0; i < kPlaces && !first_one; i++) first_one = u16(image, save.place(i));
        put16(image, captain, was ? u16(before, captain) : first_one);
    }
    // The album of the players who joined, and of those the team knows.
    const bool known = usable(before, before_ie2) && before_ie2 == ie2;
    for (const uint16_t form : {guest, second}) {
        const int unit = known ? unit_of(tables, form) : -1;
        if (unit < 0) continue;
        const uint32_t u = uint32_t(unit);
        if (!bit(before, save.at.joined, u)) clear(image, save.at.joined, u);
        if (!bit(before, save.at.listed, u) && !bit(image, save.at.met, u)) clear(image, save.at.listed, u);
    }
    if (pair >= 0) {
        const auto kept = std::ptrdiff_t(save.at.forms + kRecord * uint32_t(pair));
        if (known) std::copy_n(before.begin() + kept, kRecord, image.begin() + kept);
        else std::fill_n(image.begin() + kept, kRecord, uint8_t(0));
    }
    if (image[kSumMembers]) image[kSumMembers]--;
    save.summary();
    return true;
}

}  // namespace ntr::station
