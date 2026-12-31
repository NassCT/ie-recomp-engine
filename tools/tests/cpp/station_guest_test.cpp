// Regression tests for the train guest (ntr/station_guest.h and station.cpp), using synthetic IE1 and IE2 saves.
#include <ntr/station_guest.h>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include <ntr/common.h>
#include <ntr/online_start.h>

#include "../../runtime/game/save_file.h"
#include "../../runtime/src/game.h"
#include "../../runtime/src/game_files.h"
#include "../../runtime/src/mod_hooks.h"
#include "../../runtime/src/runtime.h"
#include "../../runtime/src/station.h"

namespace fs = std::filesystem;
using namespace ntr::station;

namespace {

int g_bad = 0;
void expect(bool ok, const char* what) {
    if (!ok) std::printf("FAIL: %s\n", what), g_bad++;
}

int g_rewind_clears = 0;
std::string g_data_dir;
ntr::station::PlayerTables g_tables;

uint16_t u16(const Bytes& d, size_t at) { return uint16_t(d[at] | d[at + 1] << 8); }
void put16(Bytes& d, size_t at, uint32_t v) { d[at] = uint8_t(v), d[at + 1] = uint8_t(v >> 8); }
void put32(Bytes& d, size_t at, uint32_t v) { put16(d, at, v), put16(d, at + 2, v >> 16); }

// Minimal player tables: unit 1 -> uid 1 (Mark), unit 2 -> uid 2, unit 3 -> uid 3,
// unit 4 -> uid 500 (guest), unit 5 -> uid 501 (guest's alternate form).
PlayerTables make_tables() {
    PlayerTables t;
    constexpr uint32_t kUnits = 2400, kBase = 96, kStat = 80, kLevels = 98;
    t.base.assign(kUnits * kBase, 0);
    t.stat.assign(kUnits * kStat, 0);
    t.uid.assign(kUnits * 2, 0);
    t.curves.assign(16 * kLevels * 4, 0);
    t.forms.assign(12, 0);
    const auto add_unit = [&](uint32_t unit, uint16_t uid, const char* name) {
        put16(t.uid, 2 * unit, uid);
        std::memcpy(&t.base[unit * kBase], name, std::strlen(name));
        t.base[unit * kBase + 0x40] = 1;     // curve 1
        t.base[unit * kBase + 0x41] = 1;     // club 1
        t.base[unit * kBase + 0x55] = 0x10;  // recruitable flag
        put16(t.stat, unit * kStat + 0x2C, 162);
        put16(t.stat, unit * kStat + 0x2E, 1);
    };
    add_unit(1, 1, "Mark");
    add_unit(2, 2, "Nathan");
    add_unit(3, 3, "Axel");
    add_unit(4, 500, "Guest");
    add_unit(5, 501, "GuestAlt");
    put16(t.forms, 0, 500);
    put16(t.forms, 2, 501);
    for (uint32_t lvl = 0; lvl < kLevels; lvl++) put32(t.curves, 4 * (kLevels + lvl), (lvl + 1) * 100);
    return t;
}

struct Layout {
    uint32_t records, team, joined, listed, met, forms, away, recent;
    std::vector<uint32_t> lists;  // from team
    const char* magic;
    const char* code;
    uint32_t data_end;
};

Layout layout(bool ie2) {
    if (ie2) return {0x13F8, 0x3FB8, 0x72C, 0x858, 0x600, 0xBC0, 0x12A8, 0x0A0E, {0x60, 0x90, 0xB0, 0xD0}, "INAZUMA2_12_EU", "BEEF", 0x7F4C};
    return {0x124C, 0x3E0C, 0x728, 0x854, 0x5FC, 0xBBC, 0, 0x0A0A, {0x60}, "INAZUMA_11_EU", "YEEF", 0x7E04};
}

constexpr uint32_t kRecord = 0x70, kUid = 0x04, kBoots = 0x10, kAcc1 = 0x12, kAcc2 = 0x14;
constexpr uint32_t kLevel = 0x4A, kSpot = 0x57, kRank = 0x58, kWalk = 0x5D;
constexpr uint32_t kItems = 0x00C0, kSumPlaces = 0x56, kSumMembers = 0x57, kSumFaces = 0x98;
constexpr uint32_t kCaptain = 0x2E, kLineup = 0x40, kLineupOther = 0x60, kFaces = 0x80;
constexpr uint16_t kPlainBoots = 151;

void fix(Bytes& img) { ntr::game::fix_checksums(img, *ntr::game::image_layout(img)); }

Bytes make_save(bool ie2, const std::vector<uint16_t>& roster = {1, 2, 3}) {
    const Layout at = layout(ie2);
    Bytes img(ntr::game::kImageSize, 0);
    std::memcpy(&img[4], at.magic, std::strlen(at.magic));
    std::memcpy(&img[0x14], at.code, 4);
    img[0x24] = 1;  // used
    put32(img, 0x4C, at.data_end - 0x40);
    put32(img, 0x50, 1000);
    std::memcpy(&img[0x5C], "Player", 6);
    for (size_t i = 0; i < roster.size(); i++) {
        const size_t r = at.records + kRecord * i;
        put16(img, r + kUid, roster[i]);
        put16(img, r + kBoots, kPlainBoots);
        img[r + kLevel] = 10;
        img[r + kSpot] = uint8_t(i + 1);
        img[r + kRank] = uint8_t(i + 1);
        if (i < 2) img[r + kWalk] = uint8_t(i + 1);
        put16(img, at.team + kLineup + 2 * i, roster[i]);
    }
    put16(img, at.team + kCaptain, roster.empty() ? 0 : roster[0]);
    if (!roster.empty()) put16(img, at.team + kFaces, roster[0]);
    if (roster.size() > 1) put16(img, at.team + kFaces + 2, roster[1]);
    for (uint32_t i = 0; i < 4; i++) img[at.team + kFaces + 0x0A + i] = uint8_t(4 - i);  // the places of the four: no uids
    std::copy_n(img.begin() + std::ptrdiff_t(at.team + kFaces), 8, img.begin() + kSumFaces);
    img[kSumPlaces] = uint8_t(roster.size());
    img[kSumMembers] = uint8_t(roster.size());
    fix(img);
    return img;
}

int find_record(const Bytes& img, bool ie2, uint16_t uid) {
    const Layout at = layout(ie2);
    for (uint32_t i = 0; i < 100; i++)
        if (u16(img, at.records + kRecord * i + kUid) == uid) return int(i);
    return -1;
}

// Bug 1: equipped boots and accessories are returned to the bag when the guest leaves.
void test_equipped_items_returned(bool ie2) {
    const Layout at = layout(ie2);
    const Bytes before = make_save(ie2);
    Bytes with = before;
    const Guest g{500, ie2 ? "ie1" : "ie2firestorm", ntr::game::image_checksum(before), {}, 1000};
    expect(guest_join(with, g, g_tables) == Joined::New, "join guest");
    const int r = find_record(with, ie2, 500);
    expect(r >= 0, "guest record exists");
    const size_t rec = at.records + kRecord * uint32_t(r);
    // Equip custom boots (180), bracelet (260), pendant (290).
    put16(with, rec + kBoots, 180);
    put16(with, rec + kAcc1, 260);
    put16(with, rec + kAcc2, 290);
    with[kItems + 180] = 0;
    with[kItems + 260] = 2;
    with[kItems + 290] = 99;  // already at cap: must stay 99
    with[kItems + kPlainBoots] = 0;
    fix(with);

    Bytes out = with;
    expect(guest_leave(out, before, 500, g_tables), "leave returns true");
    expect(out[kItems + 180] == 1, "custom boots returned to bag");
    expect(out[kItems + 260] == 3, "accessory 1 returned to bag");
    expect(out[kItems + 290] == 99, "bag count stays capped at 99");
    expect(out[kItems + kPlainBoots] == 0, "default plain boots not added to bag");

    // Round-trip: re-boarding with guest.with restores worn items without duplicating them.
    Guest saved{500, g.from, ntr::game::image_checksum(out), with, 1000};
    Bytes back = out;
    expect(guest_join(back, saved, g_tables) == Joined::Back, "re-join restores saved state");
    expect(back[kItems + 180] == 0 && back[kItems + 260] == 2, "bag counts restored without duplication");

    // His plain boots, which the game put in the bag when he changed, go with him: one pair, though both his forms wear the others.
    Bytes changed = with;
    changed[kItems + kPlainBoots] = 46;  // 45 of the player's
    put16(changed, at.forms + kBoots, 180);
    fix(changed);
    expect(guest_leave(changed, before, 500, g_tables), "leave after a change of boots");
    expect(changed[kItems + kPlainBoots] == 45 && changed[kItems + 180] == 1, "his own plain boots leave the bag, the player's come back once");

    // Default plain boots on guest must not create a phantom pair in bag.
    Bytes plain = before;
    expect(guest_join(plain, g, g_tables) == Joined::New, "join plain guest");
    plain[kItems + kPlainBoots] = 0;
    fix(plain);
    expect(guest_leave(plain, before, 500, g_tables), "leave plain guest");
    expect(plain[kItems + kPlainBoots] == 0, "plain boots never added");
}

// A full team: he took a place from the bench, whose player went to the reserve, then one of the eleven, or the first place.
void test_full_team_and_first_place(bool ie2) {
    const Layout at = layout(ie2);
    for (const bool full : {true, false}) {
        std::vector<uint16_t> roster;
        for (uint16_t uid = 600; uid < (full ? 616 : 605); uid++) roster.push_back(uid);
        const Bytes before = make_save(ie2, roster);
        Bytes img = before;
        const Guest g{500, ie2 ? "ie1" : "ie2firestorm", ntr::game::image_checksum(before), {}, 1000};
        expect(guest_join(img, g, g_tables) == Joined::New, "join a team to be put back");
        const auto rec = [&](uint16_t uid) { return at.records + kRecord * uint32_t(find_record(img, ie2, uid)); };
        const auto put = [&](uint32_t place, uint16_t uid) {
            put16(img, at.team + kLineup + 2 * place, uid);
            img[rec(uid) + kSpot] = uint8_t(place + 1);
        };
        if (full) {
            const uint8_t rank = img[rec(613) + kRank];
            img[rec(613) + kSpot] = 0, img[rec(613) + kRank] = 0, img[rec(500) + kRank] = rank;
            put(13, 604), put(4, 500);  // 613 is in the reserve, 604 on the bench
        } else {
            put(5, 600), put(0, 500);
        }
        fix(img);
        expect(guest_leave(img, before, 500, g_tables), "leave a team to be put back");
        expect(std::equal(img.begin() + at.team, img.begin() + at.team + 0x60, before.begin() + at.team), "the team is as before him");
        for (const uint16_t uid : roster) {
            const int a = find_record(img, ie2, uid), b = find_record(before, ie2, uid);
            expect(a >= 0 && img[at.records + kRecord * uint32_t(a) + kSpot] == before[at.records + kRecord * uint32_t(b) + kSpot] &&
                       img[at.records + kRecord * uint32_t(a) + kRank] == before[at.records + kRecord * uint32_t(b) + kRank],
                   "everybody has his place and his rank");
        }
    }
}

// He sits on a place of the bench that was free; the player has sent somebody to the reserve: that is the player's choice.
void test_player_choice_kept(bool ie2) {
    const Layout at = layout(ie2);
    std::vector<uint16_t> roster;
    for (uint16_t uid = 600; uid < 612; uid++) roster.push_back(uid);
    const Bytes before = make_save(ie2, roster);
    Bytes img = before;
    const Guest g{500, ie2 ? "ie1" : "ie2firestorm", ntr::game::image_checksum(before), {}, 1000};
    expect(guest_join(img, g, g_tables) == Joined::New, "join before the player's choice");
    // 611, the only one of the bench, plays instead of 604, who goes to the reserve; the guest is now the first of the bench.
    const auto rec = [&](uint16_t uid) { return at.records + kRecord * uint32_t(find_record(img, ie2, uid)); };
    put16(img, at.team + kLineup + 2 * 4, 611), put16(img, at.team + kLineup + 2 * 11, 0);
    img[rec(611) + kSpot] = 5, img[rec(604) + kSpot] = 0, img[rec(604) + kRank] = 0;
    fix(img);
    expect(guest_leave(img, before, 500, g_tables), "leave after the player's choice");
    for (uint32_t i = 0; i < 16; i++) expect(u16(img, at.team + kLineup + 2 * i) != 604, "who was sent to the reserve stays there");
}

// Taken out of the club by the player: the game leaves the other form, the album and his plain boots.
void test_excluded(bool ie2) {
    const Layout at = layout(ie2);
    Bytes before = make_save(ie2);
    before[kItems + kPlainBoots] = 45;
    fix(before);
    for (const bool changed : {false, true}) {
        Bytes img = before;  // as the game saves once he is out
        const size_t form = at.forms;
        put16(img, form + kUid, 501);
        put16(img, form + kBoots, changed ? 180 : kPlainBoots);
        img[at.joined] |= 1 << 4, img[at.listed] |= 1 << 4;  // unit 4
        img[kItems + kPlainBoots] = 46;
        put16(img, at.recent, 1), put16(img, at.recent + 2, 500);
        fix(img);
        Bytes again = img;
        expect(guest_excluded(img, before, 1000, 500, g_tables), "cleaned after an exclusion");
        expect(img == before, "nothing of him is left after an exclusion");

        Bytes full = again;  // the bag could not take his boots: the player's stay
        full[kItems + kPlainBoots] = 99;
        fix(full);
        expect(guest_excluded(full, before, 1000, 500, g_tables) && full[kItems + kPlainBoots] == 99, "a full bag loses nothing");

        Bytes other = again;  // a new game started since: its bag and its album are its own
        std::memcpy(&other[0x5C], "Nobody", 6);
        fix(other);
        expect(guest_excluded(other, before, 1000, 500, g_tables) && other[kItems + kPlainBoots] == again[kItems + kPlainBoots], "another game keeps its bag");
    }
}

// Bug 3: every team list, walker list, faces, captain, and recent-players list is scrubbed of both forms.
void test_all_team_lists_cleaned(bool ie2) {
    const Layout at = layout(ie2);
    const Bytes before = make_save(ie2);
    Bytes img = before;
    const Guest g{500, ie2 ? "ie1" : "ie2firestorm", ntr::game::image_checksum(before), {}, 1000};
    expect(guest_join(img, g, g_tables) == Joined::New, "join guest for list test");

    // Put primary (500) and alternate form (501) in every possible list.
    put16(img, at.team + kCaptain, 500);
    put16(img, at.team + kLineup + 2 * 14, 501);  // stray duplicate in main lineup
    for (const uint32_t list : at.lists) {
        put16(img, at.team + list + 2 * 2, 500);
        put16(img, at.team + list + 2 * 15, 501);
    }
    put16(img, at.team + kFaces + 2 * 2, 500);
    put16(img, at.team + kFaces + 2 * 3, 501);
    put16(img, kSumFaces + 2 * 2, 500);
    put16(img, kSumFaces + 2 * 3, 501);
    // Recent: count = 5, entries = [2, 500, 3, 501, 1]
    put16(img, at.recent, 5 | 0x40);  // preserve high bits
    put16(img, at.recent + 2, 2);
    put16(img, at.recent + 4, 500);
    put16(img, at.recent + 6, 3);
    put16(img, at.recent + 8, 501);
    put16(img, at.recent + 10, 1);
    fix(img);

    expect(guest_present(img, 500, g_tables), "guest_present detects guest");
    expect(guest_leave(img, before, 500, g_tables), "guest_leave succeeds");
    expect(!guest_present(img, 500, g_tables), "guest_present is false after guest_leave");
    expect(u16(img, at.team + kCaptain) != 500 && u16(img, at.team + kCaptain) != 501, "captain restored");
    expect(u16(img, at.team + kLineup + 2 * 14) == 0, "duplicate in main lineup cleared");
    for (const uint32_t list : at.lists)
        expect(u16(img, at.team + list + 2 * 2) == 0 && u16(img, at.team + list + 2 * 15) == 0, "extra team list cleared");
    expect(std::equal(img.begin() + at.team + kFaces + 8, img.begin() + at.team + kFaces + 16, before.begin() + at.team + kFaces + 8),
           "the places of the four are left alone");
    for (uint32_t i = 0; i < 4; i++) {
        expect(u16(img, at.team + kFaces + 2 * i) != 500 && u16(img, at.team + kFaces + 2 * i) != 501, "faces cleared");
        expect(u16(img, kSumFaces + 2 * i) != 500 && u16(img, kSumFaces + 2 * i) != 501, "summary faces cleared");
    }
    // Recent compacted to [2, 3, 1, 0, 0] with count = 3 and preserved high bits.
    expect(u16(img, at.recent) == (3 | 0x40), "recent count decremented and high bits kept");
    expect(u16(img, at.recent + 2) == 2 && u16(img, at.recent + 4) == 3 && u16(img, at.recent + 6) == 1 &&
               u16(img, at.recent + 8) == 0 && u16(img, at.recent + 10) == 0,
           "recent entries compacted cleanly");
    expect(ntr::game::image_health(img) == ntr::game::Health::Good, "checksums stay valid");
}

// Bugs 2 and 4: station_guest_saved fails closed on errors and clears rewind when the guest leaves.
void test_station_guest_saved(bool ie2) {
    const Layout at = layout(ie2);
    const fs::path dir = fs::temp_directory_path() / (ie2 ? "ie_guest_test_ie2" : "ie_guest_test_ie1");
    std::error_code ec;
    fs::remove_all(dir, ec);
    fs::create_directories(dir, ec);
    g_data_dir = dir.string();
    const std::string save_path = (dir / (ie2 ? "ie2firestorm.sav" : "ie1.sav")).string();
    const std::string guest_path = save_path + ".guest";

    const Bytes clean = make_save(ie2);
    const std::string text = guest_write({500, ie2 ? "ie1" : "ie2firestorm", ntr::game::image_checksum(clean), {}, 1000});
    {
        std::ofstream f(guest_path, std::ios::binary);
        f << text;
    }

    Bytes boarded = clean;
    g_rewind_clears = 0;
    ntr::station_guest_board(boarded, save_path);
    expect(ntr::station_guest_uid() == 500, "guest boarded");
    expect(ntr::station_guest_memory() == (uint64_t(1000) << 32 | 500), "the memory is marked with him");
    expect(g_rewind_clears == 0, "boarding does not clear rewind");

    // Corrupt / bad-checksum save -> fail closed (empty vector), guest stays active.
    Bytes corrupt = boarded;
    corrupt[0] ^= 0xFF;
    expect(ntr::station_guest_saved(corrupt).empty(), "corrupt save refused");
    expect(ntr::station_guest_uid() == 500, "guest stays active after corrupt save");
    expect(fs::exists(guest_path), ".guest file kept after corrupt save");
    expect(g_rewind_clears == 0, "rewind not cleared on corrupt save");

    // Blank (all 0xFF) save -> fail closed (empty vector).
    Bytes blank(ntr::game::kImageSize, 0xFF);
    expect(ntr::station_guest_saved(blank).empty(), "blank save refused");
    expect(ntr::station_guest_uid() == 500, "guest stays active after blank save");

    // Good save with guest missing from players[] but STILL in lineup_other -> fail closed.
    Bytes stray_team = clean;
    put16(stray_team, at.team + kLineupOther + 2, 500);
    fix(stray_team);
    expect(ntr::station_guest_saved(stray_team).empty(), "stray lineup_other save refused");
    expect(ntr::station_guest_uid() == 500, "guest stays active after stray lineup_other");
    expect(fs::exists(guest_path), ".guest file kept after stray lineup_other");
    expect(g_rewind_clears == 0, "rewind not cleared on stray lineup_other");

    if (ie2) {
        Bytes stray_away = clean;
        put16(stray_away, at.away + kUid, 500);
        fix(stray_away);
        expect(ntr::station_guest_saved(stray_away).empty(), "stray players_away save refused");
        expect(ntr::station_guest_uid() == 500, "guest stays active after stray players_away");
    }

    // Normal save while guest is aboard -> succeeds and leaves rewind alone.
    put32(boarded, 0x50, 1800);
    fix(boarded);
    const Bytes stripped = ntr::station_guest_saved(boarded);
    expect(!stripped.empty() && !guest_present(stripped, 500, g_tables), "normal save stripped cleanly");
    expect(ntr::station_guest_uid() == 500, "guest stays active while in team");
    expect(g_rewind_clears == 0, "rewind not cleared while guest stays");

    // Guest removed from roster, only stale viewing-history entry left in recent -> scrubs recent,
    // retires guest, removes .guest, and clears rewind so old frames cannot resurrect the guest.
    Bytes departed = clean;
    put16(departed, at.recent, 2);
    put16(departed, at.recent + 2, 500);
    put16(departed, at.recent + 4, 2);
    fix(departed);
    const Bytes final_save = ntr::station_guest_saved(departed);
    expect(!final_save.empty(), "departed save accepted without soft-lock");
    expect(!guest_present(final_save, 500, g_tables), "departed save has no trace in recent");
    expect(u16(final_save, at.recent) == 1 && u16(final_save, at.recent + 2) == 2, "recent preserved remaining player");
    expect(ntr::station_guest_uid() == 0, "guest uid cleared after leaving club");
    expect(!fs::exists(guest_path), ".guest file removed after leaving club");
    expect(g_rewind_clears == 1, "rewind cleared when guest leaves the club");

    // The game's memory still has his other form: the next saves of the session are cleaned too.
    Bytes later = clean;
    put16(later, at.forms + kUid, 501);
    put16(later, at.forms + kBoots, kPlainBoots);
    later[kItems + kPlainBoots] = 1;
    put32(later, 0x50, 2000);
    fix(later);
    for (int i = 0; i < 2; i++) {
        const Bytes next = ntr::station_guest_saved(later);
        expect(u16(next, at.forms + kUid) == 0 && next[kItems + kPlainBoots] == 0, "a later save is cleaned as well");
    }
    // A save written by halves goes as it is, and the next ones are still cleaned.
    Bytes torn = later;
    torn[at.records] ^= 0xFF;
    expect(ntr::station_guest_saved(torn) == torn, "a torn image is not touched");
    expect(ntr::station_guest_saved(later)[kItems + kPlainBoots] == 0, "cleaned again after a torn image");
    // Quick saves with what he left are not for a game without him.
    expect(ntr::station_guest_memory() == (uint64_t(1000) << 32 | 0x10000u | 500), "the memory is marked, and not as with him in the team");
    // A moment older than the last save, not than his coming.
    Bytes older = later;
    put32(older, 0x50, 1500);
    fix(older);
    expect(ntr::station_guest_saved(older)[kItems + kPlainBoots] == 0, "an older moment is cleaned too");
    // The same player joins this game by himself: he stays.
    Bytes met = clean;
    put16(met, at.records + kRecord * 3 + kUid, 500);
    fix(met);
    expect(ntr::station_guest_saved(met) == met, "who joined the team by himself stays");


    // Another day: he is still there, a quick save older than this launch is loaded, then he is taken out of the club.
    Bytes third = clean;
    put32(third, 0x50, 3000);
    fix(third);
    {
        std::ofstream f(guest_path, std::ios::binary);
        Bytes with = third;
        const Guest came{500, ie2 ? "ie1" : "ie2firestorm", ntr::game::image_checksum(third), {}, 1000};
        expect(guest_join(with, came, g_tables) == Joined::New, "he is there");
        f << guest_write({500, came.from, came.without, with, 1000});
    }
    Bytes again = third;
    ntr::station_guest_board(again, save_path);
    expect(ntr::station_guest_uid() == 500, "he is back");
    expect(ntr::station_guest_saved(older)[kItems + kPlainBoots] == 0, "a moment older than this launch is cleaned too");

    fs::remove_all(dir, ec);
}

// Item 1: on IE2, guest_join refuses joining when the guest's alternate form is in players_away.
void test_away_alt_form() {
    const Layout at = layout(true);
    const Bytes before = make_save(true);
    Bytes with_away = before;
    put16(with_away, at.away + kRecord * 1 + kUid, 501);  // alternate form of 500
    fix(with_away);
    const Guest g{500, "ie1", ntr::game::image_checksum(with_away), {}, 1000};
    expect(guest_join(with_away, g, g_tables) == Joined::No, "guest_join refuses when alt form is in players_away");
    expect(find_record(with_away, true, 500) < 0, "guest record not inserted when alt form is away");
}

// He walked with the hero and played for one of the eleven: both have their places back, and nobody is there twice.
void test_places_given_back(bool ie2) {
    const Layout at = layout(ie2);
    std::vector<uint16_t> roster;
    for (uint16_t uid = 1; uid <= 3; uid++) roster.push_back(uid);
    for (uint16_t uid = 600; uid < 610; uid++) roster.push_back(uid);  // eleven, and two on the bench
    const Bytes before = make_save(ie2, roster);
    Bytes img = before;
    const Guest g{500, ie2 ? "ie1" : "ie2firestorm", ntr::game::image_checksum(before), {}, 1000};
    expect(guest_join(img, g, g_tables) == Joined::New, "join guest for the places");
    const auto rec = [&](uint16_t uid) { return at.records + kRecord * uint32_t(find_record(img, ie2, uid)); };
    const auto place = [&](const Bytes& d, uint32_t i) { return u16(d, at.team + kLineup + 2 * i); };
    // He changes places with the player of the 5th, and walks instead of player 2.
    const uint16_t fifth = place(img, 4);
    put16(img, at.team + kLineup + 2 * 4, 500), put16(img, at.team + kLineup + 2 * 13, fifth);
    img[rec(500) + kSpot] = 5, img[rec(fifth) + kSpot] = 14;
    img[rec(500) + kWalk] = 2, img[rec(2) + kWalk] = 0;
    put16(img, at.team + kFaces + 2, 500);
    fix(img);
    expect(guest_leave(img, before, 500, g_tables), "leave after the places");
    expect(place(img, 4) == fifth, "who had the place in the eleven has it back");
    expect(place(img, 11) == place(before, 11) && place(img, 12) == place(before, 12) && place(img, 13) == 0, "the bench is as before");
    expect(u16(img, at.team + kFaces + 2) == 2 && img[rec(2) + kWalk] == 2, "who walked before him walks again");
    // Everybody has walked: his place there stays empty rather than one player twice.
    int threes = 0;
    Bytes with = before;
    expect(guest_join(with, g, g_tables) == Joined::New, "join guest again");
    for (uint32_t i = 0; i < 4; i++) put16(with, at.team + kFaces + 2 * i, i == 3 ? 500 : i + 1);
    with[at.records + kRecord * uint32_t(find_record(with, ie2, 500)) + kWalk] = 4;
    fix(with);
    expect(guest_leave(with, before, 500, g_tables), "leave as the fourth");
    for (uint32_t i = 0; i < 4; i++) threes += u16(with, at.team + kFaces + 2 * i) == 3;
    expect(threes == 1, "nobody is twice among the four");
}

}  // namespace

// Minimal stubs required to link station.cpp standalone.
namespace ntr {
uint8_t* g_read_pages[1u << 20];
uint8_t* g_write_pages[1u << 20];
uint32_t slow_read32(uint32_t) { return 0; }
uint16_t slow_read16(uint32_t) { return 0; }
uint8_t slow_read8(uint32_t) { return 0; }
void slow_write32(uint32_t, uint32_t) {}
void slow_write16(uint32_t, uint16_t) {}
void slow_write8(uint32_t, uint8_t) {}
const GameVersion& game_version() {
    static const GameVersion v = {"YEEF", "ie1", "IE1", "", "", "", "fr"};
    return v;
}
const char* file_stem() { return "ie1"; }
std::string host_data_path() { return g_data_dir + "/"; }
std::string host_base_path() { return g_data_dir + "/"; }
bool host_online_session() { return false; }
const Config& host_config() {
    static const Config c;
    return c;
}
bool config_load(const std::string&, Config&) { return false; }
FILE* open_file(const fs::path& path, const char* mode) { return std::fopen(path.string().c_str(), mode); }
fs::path fs_path(const std::string& utf8) { return fs::path(utf8); }
const std::vector<uint8_t>& card_save_data() {
    static const std::vector<uint8_t> empty;
    return empty;
}
void rewind_clear() { g_rewind_clears++; }
void call_address(Cpu&, uint32_t) {}
void log_printf(const char*, ...) {}
bool Config::get_bool(const std::string&, const std::string&) const { return false; }
const NitroFile* game_file_find(std::string_view name) {
    static NitroFile f[5];
    if (name.find("unitbase.dat") != std::string_view::npos) return f[0].id = 0, &f[0];
    if (name.find("unitstat.dat") != std::string_view::npos) return f[1].id = 1, &f[1];
    if (name.find("unitno.dat") != std::string_view::npos) return f[2].id = 2, &f[2];
    if (name.find("lvup_exp.dat") != std::string_view::npos) return f[3].id = 3, &f[3];
    if (name.find("unitchange.dat") != std::string_view::npos) return f[4].id = 4, &f[4];
    return nullptr;
}
std::vector<uint8_t> game_file_current(uint16_t id) {
    switch (id) {
        case 0: return g_tables.base;
        case 1: return g_tables.stat;
        case 2: return g_tables.uid;
        case 3: return g_tables.curves;
        case 4: return g_tables.forms;
        default: return {};
    }
}
bool game_file_replace(uint16_t, uint32_t, GameFileLoader, std::string) { return true; }
bool online_start_open_save(Cpu&, const online::OnlineStartAddresses&) { return false; }
void online_start_travel(Cpu&, const online::OnlineStartAddresses&, const char*, uint8_t, uint32_t) {}
namespace modhooks {
bool locked() { return false; }
bool resolve(const std::string&, Target&, std::string&) { return false; }
int32_t add(const void*, const Target&, int32_t, IeHookFn, void*) { return -1; }
void call_original(IeHookCall*) {}
}  // namespace modhooks
namespace online {
bool is_online_cartridge(std::string_view, Cartridge&, bool) noexcept { return true; }
uint32_t ie2_bss_shift(Cartridge) noexcept { return 0; }
int online_game_of(Cartridge) noexcept { return 1; }
OnlineStartAddresses online_start_addresses(Cartridge) noexcept { return {}; }
}  // namespace online
}  // namespace ntr

int main() {
    g_tables = make_tables();
    for (const bool ie2 : {false, true}) {
        test_equipped_items_returned(ie2);
        test_all_team_lists_cleaned(ie2);
        test_excluded(ie2);
        test_full_team_and_first_place(ie2);
        test_player_choice_kept(ie2);
        test_station_guest_saved(ie2);
        test_places_given_back(ie2);
    }
    test_away_alt_form();
    if (!g_bad) std::printf("ok\n");
    return g_bad != 0;
}
