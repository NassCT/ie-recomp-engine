// The guest of the station (docs/features/STATION.md): one player of the other game, in the team until the train goes
// back. Off unless NTR_STATION_GUEST=1.
//
// He is only ever in the save the game has in memory. The pure part, here: he is put in the 64 KiB image when it is read
// (join) and taken out of each image the game writes before it goes to the disk (leave). No file of the player's ever holds him.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace ntr::station {

using Bytes = std::vector<uint8_t>;

// The cartridge's own tables of players (data_iz/logic): unitbase, unitstat, unitno, lvup_exp and unitchange.
struct PlayerTables {
    Bytes base, stat, uid, curves, forms;
    bool ok() const;
};

struct Candidate {
    uint16_t uid = 0;
    std::string name;  // UTF-8
};
// Who may come from `home` to `away`: players of the team, then of the reserve, that the other save has not, nor will get
// from its story. The two are images of European saves of the two games.
std::vector<Candidate> guest_candidates(const Bytes& home, const Bytes& away, const PlayerTables& home_tables);

// What is kept beside a save (<save>.guest) while it has a guest.
struct Guest {
    uint16_t uid = 0;
    std::string from;        // the other game's file stem
    uint32_t without = 0;    // the checksum of the save he goes to, as it was last written, without him
    Bytes with;              // the same save as the game had it, with him; empty before his first save
    uint32_t since = 0;      // how long the game had been played (play_frames) when he came
};
uint32_t play_frames(const Bytes& image);
std::string guest_write(const Guest& guest);
bool guest_read(const std::string& text, Guest& guest);
// Whether a guest's file is of this save: the one it was written with, or the same game later on.
bool guest_fits(const Bytes& image, const Guest& guest);

enum class Joined {
    No,     // he cannot: nothing is changed
    New,    // on the bench, or in the reserve when the team is full, at the team's level
    Back,   // where he was when the game was last saved
};
Joined guest_join(Bytes& image, const Guest& guest, const PlayerTables& tables);

// `before`: the last save without him, for whom he had replaced. False when he is not there (the player let him go):
// nothing is changed.
bool guest_leave(Bytes& image, const Bytes& before, uint16_t uid, const PlayerTables& tables);
// Whether the guest (or his other form) still appears anywhere in the save image (players, away slots, team lists,
// captain, faces, walkers, summary faces, or recent-players list).
bool guest_present(const Bytes& image, uint16_t uid, const PlayerTables& tables);
// The player took him out of the club himself: what the game leaves of him goes too (his plain boots in the bag, his
// other form, the album, the last players shown). `before`: the save without him, `since`: Guest::since. False: not a save one can read.
bool guest_excluded(Bytes& image, const Bytes& before, uint32_t since, uint16_t uid, const PlayerTables& tables);
int unit_of(const PlayerTables& tables, uint16_t uid);

}  // namespace ntr::station
