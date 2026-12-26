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
uintptr_t fiber_stack_top(uintptr_t sp);  // end of the fiber stack holding sp, 0 outside of them (crash report)
uintptr_t fiber_region();         // base address of the stacks (part of a savestate's identity)
// Where the game's image starts in this run (0 where it is not looked up). A savestate names
// code by its offset from there, and fiber_state moves the saved stacks' pointers into the
// image when it was loaded elsewhere (Android: position-independent).
uintptr_t fiber_image_base();
// `value` moved from an image that started at old_base (size bytes) to this run's image; other
// values unchanged.
uint64_t relocate_into_image(uint64_t value, uintptr_t old_base, uintptr_t size);
void fiber_state(StateIo& io);

}  // namespace ntr
