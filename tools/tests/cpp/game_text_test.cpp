// The game's letters as Unicode (runtime/src/game_text.h).
#include "game_text.h"

#include <cstdio>
#include <string>

static int failed = 0;

static void check(const std::string& bytes, size_t size, const std::string& expected) {
    const std::string got = ntr::game_text(reinterpret_cast<const uint8_t*>(bytes.data()), size);
    if (got == expected) return;
    std::printf("got \"%s\" instead of \"%s\"\n", got.c_str(), expected.c_str());
    failed++;
}

int main() {
    const std::string padded = std::string("Abc def") + '\0' + "rest";
    check(padded, padded.size(), "Abc def");                    // up to its 0
    check("Abcdef", 3, "Abc");                                  // a full field has no 0
    check("two\nlines  ", 11, "two lines");                     // one line, no spaces at the end
    check("\xBA", 1, "\xC3\xA9");                               // the game's own letter é
    check("\x81\x68V\x81\x68", 5, "\"V\"");                     // Shift-JIS quotes
    check("a\x82\xA0" "b", 4, "ab");                            // a letter it does not know, both its bytes
    check("a\x82", 2, "a");                                     // cut in the middle of one
    // letters a translation adds (tools/ntr/letters.py): the first and last of each row, then past the end
    check("\x85\x85\x85\xFC\x86\x80\x86\x83\x86\x8E\x86\x8F", 12, "\u0105\u017C\u017D\u00DF\u00BB");

    // a mod's letters.txt: the letters it drew over the game's
    const std::vector<int> bad = ntr::read_letters("\xEF\xBB\xBF# what the fonts show\r\n\xC3\xA9 = \xC4\x99\r\n\n\xC3\xA0=\xC4\x85\n# = \xC5\x82\nab = c\n\xC3\xA8 =\n\xC3\xA8", ntr::shown_letters());
    if (bad != std::vector<int>{6, 7, 8} || ntr::shown_letters().size() != 3) std::printf("letters.txt read wrong\n"), failed++;
    check("\xBA#", 2, "\xC4\x99\xC5\x82");  // é, then #
    if (ntr::game_text_encode("\xC4\x99") != "\xBA") std::printf("the letter drawn over is not found back\n"), failed++;
    if (ntr::game_text_encode("a\xC5\x82") != "a#") std::printf("a plain letter drawn over is not found back\n"), failed++;
    ntr::ShownLetters none;
    if (ntr::read_letters("\xC3\xA0=\xF0\x9F\x98\x80", none).size() != 1 || !none.empty()) std::printf("a letter past U+FFFF is taken\n"), failed++;
    return failed != 0;
}
