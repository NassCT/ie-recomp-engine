// The result of the 3D test as a message (runtime/src/test_3d_message.h).
#include "test_3d_message.h"

#include <cstdio>

using namespace ntr;

static int failures = 0;
#define CHECK(x) \
    do { \
        if (!(x)) std::printf("%d: %s\n", __LINE__, #x), failures++; \
    } while (0)

int main() {
    CHECK(test_3d_message("In short: fine", "3D test\nGraphics card: a `b`\n  screen A, picture 1: 3 pixels\n\nWhile playing: 600\n") ==
          "```\nIn short: fine\n3D test\nGraphics card: a 'b'\nWhile playing: 600\n```");
    std::string many;
    for (int i = 0; i < 100; i++) many += std::string(80, 'x') + "\n";
    const std::string cut = test_3d_message("s", many);
    CHECK(cut.size() <= kLongest3dMessage && cut.size() > 1800 && cut.ends_with("x\n```"));
    CHECK(test_3d_message(std::string(5000, 'y'), std::string(5000, 'z')).size() <= kLongest3dMessage);
    CHECK(test_3d_message("s", "no end of line") == "```\ns\nno end of line\n```");
    if (!failures) std::puts("ok");
    return failures != 0;
}
