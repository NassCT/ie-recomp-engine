// The station, engine side (ntr/station.h, docs/features/STATION.md): from Inazuma Eleven to Inazuma Eleven 2 and
// back without the launcher. station.cpp has the files, the agent and the arrival; host.cpp the save, the card and
// the change of process. Never online, never on a phone.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include <ntr/guest.h>

namespace ntr {

// The other game, prepared beside this one, with a save.
struct StationOther {
    std::string exe, pak, stem;
    bool ie2 = false;
    bool open = false;  // its station is
};

// What the pause menu says of the train, read from the files again at each call, whatever the option.
enum class StationNews {
    NoLine,   // never a train for this cartridge, or not here (online, a phone)
    NoGame,   // the other game is not prepared beside this one
    NoSave,   // it is, without a save (or none that can be read)
    Closed,   // the station of its save is not open yet
    Ready,
};
struct StationReport {
    StationNews news = StationNews::NoLine;
    bool to_ie2 = false;  // the other game is Inazuma Eleven 2
};
StationReport station_report();

bool station_failed();                // it was asked for and the other game is there, but this game's files or program refuse it
bool station_forced();                // the train runs whatever the option says: it opened this game, or NTR_STATION=1
bool station_on();                    // there is a train: the option is on and the other game is there
const StationOther& station_other();
void station_put_agent();             // the agent in the chapters' scripts; before game_files_commit()
bool station_take_go();               // the player said yes to the agent (read once)

// This game was opened by the train: it starts in the world, at the station when the save allows it.
bool station_arrives();
bool station_walks();                 // in the world: the save was elsewhere, the travel map's way to the station is open
void station_travel(Cpu& c);          // takes it, between two frames of the game's main loop
uint32_t station_reset_parameter();   // the reset parameter that skips the start's logos, 0 for none (boot.cpp)

// Between the processes: the first game waits while the other one plays, and starts what is asked next.
inline constexpr int kStationExitCode = 76;       // « take the train back »
inline constexpr int kStationRestartCode = 75;    // « Restart », as the launcher's own code
bool station_child();                 // this process was started by the train

// The guest (ntr/station_guest.h): a player of the other game, only ever in the save as the game has it in memory.
struct StationTraveller {
    uint16_t uid;
    std::string name;
};
bool station_guest_on();                                   // the player may take one along: [game] station_guest
std::vector<StationTraveller> station_guest_choices();     // who may come to the other game; empty with the option off
void station_guest_send(uint16_t uid);                     // this one, 0 for nobody: noted beside the other game's save
void station_guest_board(std::vector<uint8_t>& image, const std::string& save_path);  // the save was read: he comes in
uint16_t station_guest_uid();                              // who is here, 0 for nobody
// Whose traces the game's memory holds: the guest, or (bit 16 set) who was one since the game was opened: a moment with him
// is not for after he left, where he would stay for good. The high half tells one of his visits from another. 0: nobody.
uint64_t station_guest_memory();
std::vector<uint8_t> station_guest_without(const std::vector<uint8_t>& image);        // the same save without him
std::vector<uint8_t> station_guest_saved(const std::vector<uint8_t>& image);          // the game saved: what goes to the disk
void station_guest_home();                                 // the train takes him back

}  // namespace ntr
