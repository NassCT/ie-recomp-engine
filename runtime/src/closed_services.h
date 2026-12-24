// The gifts of the closed online services (closed_services.cpp).
#pragma once
#include <cstdint>

namespace ntr {

// Sets every gift in the 4 bytes of the save; false when they were all there.
bool gifts_add(uint8_t (&gifts)[4]);
bool gifts_missing();  // some of them are not in the save the game has loaded
void closed_services_install_hooks();  // once, before the native mods (mods_apply)

}  // namespace ntr
