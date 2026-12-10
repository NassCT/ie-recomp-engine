// Cooperative fibers on top of a small hand-written context switch, for x86-64 (Windows and
// System V ABIs) and ARM64.
#pragma once

#include <cstddef>
#include <cstdint>

namespace ntr {

class StateIo;
struct Fiber;

// Turns the calling OS thread into the main fiber. Must come before any other call below.
Fiber* fiber_init_main();
// A new suspended fiber that will run entry(arg) when first switched to; stack_size may not
// exceed kFiberStackSize. The entry function must never return.
Fiber* fiber_create(void (*entry)(void*), void* arg, size_t stack_size);
Fiber* fiber_current();
void fiber_switch(Fiber* to);
void fiber_destroy(Fiber* f);  // not allowed on the fiber that is running

constexpr size_t kFiberStackSize = 1u << 20;  // 1 MiB, the size of every fiber stack

// For savestates (savestate.cpp). Fibers are named by index, and the stacks of all fibers
// except the main one are saved and restored at their original addresses, which only works
// with the very same build.
int fiber_index(const Fiber* f);  // -1 for null, -2 for the main fiber
Fiber* fiber_at(int index);       // inverse of fiber_index; null for a slot not in use
uintptr_t fiber_region();         // base address of the stacks (part of a savestate's identity)
void fiber_state(StateIo& io);

}  // namespace ntr
