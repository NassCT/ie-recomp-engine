// The game engine's cooperative task system (main RAM 0x0206EDC0-0x0206F0B0), run on host
// fibers.
//
// There are 16 task slots, each with its own guest stack. Task_RunAll gives every live
// task one turn per frame; a task hands control back with Task_Yield (usually via
// Task_YieldFrames) and terminates with Task_Exit. The guest code switches by storing sp
// in a table and popping a return address off the other task's stack, which jumps into
// the middle of Task_Yield (0x0206EE98), a place recompiled code cannot enter. So each
// task gets a fiber here, and switching fibers replaces switching guest stacks.
//
// Guest data: NTR_TASK_CURRENT (from game_<game>.h) is the index of the running task and
// NTR_TASK_SP the table of saved sp values, 0 marking a free slot. Task_Create lays out the
// first frame of a new task's stack as
//   [resume address][r0..r11 given to the task][entry point]
// and the resume path pops r0-r11 and jumps to the entry (Task_Trampoline).
#include <cstdlib>

#include "fiber.h"
#include "game.h"
#include "runtime.h"

namespace ntr {

namespace {

constexpr uint32_t kCurrentTaskAddr = NTR_TASK_CURRENT;
constexpr uint32_t kTaskSpTable = NTR_TASK_SP;
constexpr int kTaskSlots = 16;
constexpr size_t kTaskFiberStack = 1u << 20;

struct TaskSlot {
    Fiber* fiber = nullptr;
    uint32_t sp = 0;  // value this code last stored in the sp table; a different one means a new task
    Cpu regs{};
};
TaskSlot g_slots[kTaskSlots];

// Fiber and registers of whoever called Task_RunAll.
Fiber* g_runner = nullptr;
Cpu g_runner_regs{};
// Fiber of a task that just exited; it cannot delete itself, so the runner does.
Fiber* g_exited = nullptr;
TaskFrameHook g_frame_hook = nullptr;

uint32_t sp_slot_addr(int index) { return kTaskSpTable + uint32_t(index) * 4; }

void load_registers(Cpu& c, const Cpu& snapshot) {
    cpsr_write(c, cpsr_read(snapshot), 0xFFFFFFFF);
    c = snapshot;
}

// First code run on a task's fiber: unpacks the frame built by Task_Create.
void task_fiber_main(void* arg) {
    const int index = int(reinterpret_cast<intptr_t>(arg));
    Cpu& c = cpu();
    uint32_t frame = rd32(sp_slot_addr(index)) + 4;  // past the resume address
    for (int r = 0; r < 12; r++) {
        c.r[r] = rd32(frame);
        frame += 4;
    }
    const uint32_t entry = rd32(frame);
    c.r[2] = entry;
    c.r[13] = frame + 4;
    c.r[14] = 0;
    call_address(c, entry);
    unhandled(c, entry, "task entry returned instead of calling Task_Exit");
}

void give_turn(Cpu& c, int index) {
    TaskSlot& slot = g_slots[index];
    const uint32_t table_sp = rd32(sp_slot_addr(index));
    if (slot.fiber != nullptr && table_sp != slot.sp) {
        // The guest put a different task in this slot: drop the old fiber.
        fiber_destroy(slot.fiber);
        slot.fiber = nullptr;
    }
    g_runner = fiber_current();
    g_runner_regs = c;
    if (slot.fiber == nullptr) {
        slot.fiber = fiber_create(task_fiber_main, reinterpret_cast<void*>(intptr_t(index)), kTaskFiberStack);
    }
    fiber_switch(slot.fiber);
    load_registers(c, g_runner_regs);
    if (g_exited != nullptr) {
        fiber_destroy(g_exited);
        g_exited = nullptr;
    }
}

// Index of the running task, or -1 if the guest value is out of range.
int current_index() {
    const int index = int(rd32(kCurrentTaskAddr));
    return (index >= 0 && index < kTaskSlots) ? index : -1;
}

}  // namespace

// True if `f` belongs to the task system (a thread interrupted inside a task resumes on
// the task's fiber, so such a fiber must not be freed by the thread code).
bool task_uses_fiber(const Fiber* f) {
    if (f == g_runner) return true;
    for (const TaskSlot& slot : g_slots) {
        if (slot.fiber == f) return true;
    }
    return false;
}

void task_state(StateIo& io) {
    io.section("TASK");
    for (TaskSlot& slot : g_slots) {
        int32_t fiber = fiber_index(slot.fiber);
        io.value(fiber);
        io.value(slot.sp);
        io.value(slot.regs);
        if (io.loading()) slot.fiber = fiber_at(fiber);
    }
    int32_t runner = fiber_index(g_runner);
    int32_t exited = fiber_index(g_exited);
    io.value(runner);
    io.value(g_runner_regs);
    io.value(exited);
    if (io.loading()) {
        g_runner = fiber_at(runner);
        g_exited = fiber_at(exited);
    }
}

void set_task_frame_hook(TaskFrameHook hook) { g_frame_hook = hook; }

void hle_task_run_all(Cpu& c, GuestFn) {
    for (int index = 0; index < kTaskSlots; index++) {
        wr32(kCurrentTaskAddr, uint32_t(index));
        if (rd32(sp_slot_addr(index)) == 0) continue;
        give_turn(c, index);
    }
    if (g_frame_hook != nullptr) {
        // The hook runs on the shared registers (a game function it calls may switch threads,
        // which moves the registers through c), then Task_RunAll's caller gets its own back.
        const uint32_t current = rd32(kCurrentTaskAddr);
        const Cpu saved = c;
        g_frame_hook(c);
        load_registers(c, saved);
        wr32(kCurrentTaskAddr, current);
    }
}

void hle_task_yield(Cpu& c, GuestFn) {
    const int index = current_index();
    if (index < 0 || g_runner == nullptr || g_slots[index].fiber != fiber_current()) {
        unhandled(c, c.r[14], "Task_Yield outside a task");
    }
    TaskSlot& slot = g_slots[index];
    // Same sp the guest would store: 13 registers plus the resume address pushed.
    slot.sp = c.r[13] - 14 * 4;
    wr32(sp_slot_addr(index), slot.sp);
    slot.regs = c;
    fiber_switch(g_runner);
    load_registers(c, slot.regs);
}

void hle_task_exit(Cpu& c, GuestFn) {
    const int index = current_index();
    if (index < 0 || g_slots[index].fiber != fiber_current()) {
        unhandled(c, c.r[14], "Task_Exit outside a task");
    }
    wr32(sp_slot_addr(index), 0);
    g_exited = g_slots[index].fiber;
    g_slots[index] = TaskSlot{};
    fiber_switch(g_runner);
    std::abort();  // an exited task is never switched back to
}

}  // namespace ntr
