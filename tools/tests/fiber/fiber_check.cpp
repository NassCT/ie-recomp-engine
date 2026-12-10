// Checks runtime/src/fiber.cpp on its own (tools/tests/test_fiber.py): fibers that switch
// back and forth keep their callee-saved registers, integer and floating point, their stack
// and their place. Built for the host and, when a cross compiler is there, for ARM64 (run
// with qemu): the context switch is hand-written assembly for each.
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>

#include "fiber.h"

namespace ntr {
void log_printf(const char* fmt, ...) {
    va_list a;
    va_start(a, fmt);
    std::vfprintf(stderr, fmt, a);
    va_end(a);
}
}  // namespace ntr

using namespace ntr;

Fiber* g_main;
Fiber* g_a;
Fiber* g_b;
long g_steps = 0;

// Deep enough to use the fiber's own stack; keeps values in callee-saved registers across
// the switches made inside it.
double work(int depth, double x, Fiber* other) {
    volatile double keep = x * 1.5;
    long mine = depth * 7 + 3;
    if (depth % 8 == 0) fiber_switch(other);
    double r = depth ? work(depth - 1, x + 1.0, other) : 0.0;
    if (mine != depth * 7 + 3 || keep != x * 1.5) {
        std::printf("FAIL: a value changed across a switch at depth %d\n", depth);
        std::fflush(stdout);
        std::abort();
    }
    return r + std::sqrt(x);
}

void entry_a(void*) {
    double total = 0;
    for (int i = 0; i < 200; i++) {
        total += work(64, i, g_b);
        g_steps++;
    }
    std::printf("a=%.6f\n", total);
    fiber_switch(g_main);
}

void entry_b(void*) {
    double total = 0;
    for (;;) {
        total += work(40, 0.5, g_a);
        g_steps++;
        if (g_steps > 1000000) break;
    }
}

int main() {
    g_main = fiber_init_main();
    g_a = fiber_create(entry_a, nullptr, 256 << 10);
    g_b = fiber_create(entry_b, nullptr, 256 << 10);
    double before = 3.25;
    fiber_switch(g_a);
    if (before != 3.25) return 2;
    std::printf("steps=%ld\nok\n", g_steps);
    return 0;
}
