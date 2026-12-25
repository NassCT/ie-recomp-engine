// The online start (online_start.cpp): what the host and the engine share.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include <ntr/guest.h>
#include <ntr/online_bridge.h>
#include <ntr/online_start.h>

namespace ntr {

bool online_start_ready();          // the hooks are in place
int online_start_fade(int screen);  // a screen's fade level (0 the top one; -0x100: black)
void online_start_name_tick();      // a new character's name that came after the start

// Our save image: nothing saved yet / whole and known. Anything else stops the online start.
bool online_save_blank(const std::vector<uint8_t>& image);
bool online_save_readable(const std::vector<uint8_t>& image);

// The same opening without a server, for the station (station.cpp): the save in memory put in the game's variables; and
// the travel map's way to one of its places, which the chapter's script then takes.
bool online_start_open_save(Cpu& c, const online::OnlineStartAddresses& at);
void online_start_travel(Cpu& c, const online::OnlineStartAddresses& at, const char* map, uint8_t place, uint32_t script);

// Host side (host.cpp).
bool host_online_start(online::Cartridge& cart);  // this session starts straight in the world
std::string host_online_name();                   // the character's name, "" until the server gave it
bool host_online_name_expected();                 // a server is there to give it
void host_online_loading();                       // the loading card is back
bool host_online_menu_save();                     // the field menu's « Save »: ours instead; false: the game's
void host_online_resumed();                       // the player's exact moment is back: no card
void host_online_check_save();                    // after the save was opened: stops on a bad one
[[noreturn]] void host_online_refuse_save();      // the message, then the end; writes nothing

}  // namespace ntr
