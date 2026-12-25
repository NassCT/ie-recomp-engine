// quick_press.h: a press shorter than a frame reaches the game, a longer one is left alone.
#include <cstdio>
#include "quick_press.h"

#define CHECK(x) \
    do { if (!(x)) { std::printf("line %d: %s\n", __LINE__, #x); return 1; } } while (0)

int main() {
    using namespace ntr;
    constexpr uint16_t A = 1, Right = 0x10, Left = 0x20, Up = 0x40, Down = 0x80;
    {   // down and up in the same pass: three frames of it, no more
        QuickPress q;
        CHECK(q.held(A, 100) == A);
        CHECK(q.held(0, 100) == A);
        CHECK(q.tick(100) == A && q.tick(101) == A && q.tick(102) == A);
        CHECK(q.tick(103) == 0);
    }
    {   // a normal press ends with the key
        QuickPress q;
        q.held(A, 10);
        CHECK(q.tick(12) == A);
        CHECK(q.held(0, 13) == 0 && q.tick(13) == 0);
    }
    {   // let go early while another button is held; pressed again before the end
        QuickPress q;
        q.held(A | Up, 5);
        CHECK(q.held(Up, 6) == (A | Up));
        CHECK(q.tick(8) == Up);
        q.held(Up | A, 9), q.held(Up, 9), q.held(Up | A, 10);
        CHECK(q.tick(30) == (Up | A));
    }
    {   // a direction never overlaps its opposite
        QuickPress q;
        q.held(Left, 1);
        CHECK(q.held(Right, 1) == Right);
        CHECK(q.held(Left, 1) == Left);
        CHECK(q.held(Down | Left, 1) == (Down | Left));
        CHECK(q.held(Up, 1) == (Up | Left));
    }
    {   // a menu took the inputs
        QuickPress q;
        q.held(A, 1), q.held(0, 1);
        q.clear();
        CHECK(q.tick(1) == 0);
    }
    {   // the frame counter went back (a quick save was loaded)
        QuickPress q;
        q.held(A, 500), q.held(0, 500);
        CHECK(q.tick(20) == 0);
    }
    {   // the stylus
        QuickTouch t;
        t.press(7);
        CHECK(!t.release(7) && t.letting_go());
        CHECK(!t.tick(7) && !t.tick(9) && t.tick(10) && !t.tick(11));
        t.press(20);
        CHECK(t.release(23) && !t.letting_go());
        t.press(30), t.release(30), t.press(31);
        CHECK(!t.tick(40));
    }
    std::puts("ok");
}
