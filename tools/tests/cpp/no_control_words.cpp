// For the tests that build the 2D engine without the words of the games (control_words.cpp).
#include <ntr/control_words.h>

namespace ntr {

void control_words_line(bool, uint32_t, const uint16_t*, const uint16_t*, const uint8_t*, uint16_t, uint8_t) {}
void control_words_same_line(bool, uint32_t, bool, uint16_t) {}
void control_words_no_line(bool) {}
bool control_words_wanted() { return true; }
void control_words_vblank(bool) {}
bool control_picture_in(const uint32_t*, int, int) { return false; }

}  // namespace ntr
