// The graphics card that stops answering (runtime/src/card_loss.h): test_card_loss.py.
#include "card_loss.h"

#include <cstdio>
#include <cstdlib>

using namespace ntr::card_loss;

#define CHECK(x) do { if (!(x)) { std::printf("line %d: %s\n", __LINE__, #x); std::exit(1); } } while (0)

int main() {
    CHECK(says_lost("vkQueueSubmit VK_ERROR_DEVICE_LOST"));
    CHECK(says_lost("Failed to present! Error Code: The GPU device instance has been suspended. (0x887A0005)"));
    CHECK(says_lost("x (0x887A0006)") && says_lost("x (0x887A0007)") && says_lost("x (0x887A0020)"));
    CHECK(!says_lost("") && !says_lost("VK_ERROR_OUT_OF_DATE_KHR") && !says_lost("Window is minimized (0x887A0001)"));

    const int64_t now = 1'800'000'000;
    const CardLoss back = read(text_of({2, true}, now), now + 5);
    CHECK(back.times == 2 && back.stopped);
    CHECK(read(text_of({1, false}, now), now).times == 1 && !read(text_of({1, false}, now), now).stopped);
    CHECK(read(text_of({1, false}, now), now + kFresh).times == 1);
    CHECK(read(text_of({1, false}, now), now + kFresh + 1).times == 0);  // a start that never came
    CHECK(read(text_of({1, false}, now), now - 1).times == 0);           // the clock was put back
    for (const char* bad : {"", "x", "1", "1 0", "0 0 1800000000", "-3 0 1800000000", "100 0 1800000000"}) CHECK(read(bad, now).times == 0);

    CHECK(in_a_row(0, 1000) == 1 && in_a_row(1, 1000) == 2 && in_a_row(1, kSteadyMs) == 1 && in_a_row(99, 0) == 99);
    CHECK(draw_after(0) == Draw::AsSet && draw_after(1) == Draw::AsSet);
    CHECK(draw_after(2) == Draw::OlderApi && draw_after(3) == Draw::Processor && draw_after(99) == Draw::Processor);
    std::puts("ok");
}
