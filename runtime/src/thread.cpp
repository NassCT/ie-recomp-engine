// NitroSDK OS threads mapped onto host fibers.
//
// OS_SaveContext / OS_LoadContext switch threads by overwriting sp and pc, which recompiled
// code cannot do. Instead every guest thread owns a host fiber. Saving a context records
// the current fiber plus a CPU snapshot; loading it puts the snapshot back and switches to
// that fiber. A context that was never saved (a fresh thread) gets a new fiber that starts
// at the pc stored in the guest context.
//
// Guest OSContext layout: +0x00 cpsr, +0x04 r0..r12, +0x38 sp, +0x3C lr, +0x40 pc + 4,
// +0x44 sp_svc, +0x48 divider (CP) context.
#include <algorithm>
#include <cstdlib>
#include <unordered_map>
#include <utility>
#include <vector>

#include "fiber.h"
#include "game.h"
#include "runtime.h"

#ifndef NTR_ITCM_IRQ_TABLE_POOL
#define NTR_ITCM_IRQ_TABLE_POOL 0x01FF8050u
#endif
#ifndef NTR_ITCM_IRQ_QUEUE_POOL
#define NTR_ITCM_IRQ_QUEUE_POOL 0x01FF81A8u
#endif
#ifndef NTR_ITCM_THREAD_INFO_POOL
#define NTR_ITCM_THREAD_INFO_POOL 0x01FF81ACu
#endif

namespace ntr {

void hle_os_load_context(Cpu& c, GuestFn);
bool task_uses_fiber(const Fiber* f);  // task.cpp

namespace {

// OSContext field offsets.
constexpr uint32_t kCtxCpsr = 0x00;
constexpr uint32_t kCtxGpr = 0x04;
constexpr uint32_t kCtxSp = 0x38;
constexpr uint32_t kCtxLr = 0x3C;
constexpr uint32_t kCtxPcPlus4 = 0x40;

// OSThread field offsets and values.
constexpr uint32_t kThreadState = 0x64;
constexpr uint32_t kThreadNext = 0x68;
constexpr uint32_t kThreadQueue = 0x78;  // queue the thread sleeps on (+0x78, +0x7C)
constexpr uint32_t kThreadLink = 0x80;   // next sleeper in the same queue
constexpr uint32_t kStateReady = 1;

// OSThreadInfo field offsets.
constexpr uint32_t kInfoRescheduleFlag = 0x0;
constexpr uint32_t kInfoCurrent = 0x4;
constexpr uint32_t kInfoList = 0x8;
constexpr uint32_t kInfoSwitchCallback = 0xC;

constexpr size_t kThreadFiberStack = 1u << 20;

// A context saved on the host side: the fiber to resume and the registers it had.
struct SavedContext {
    Fiber* fiber = nullptr;
    Cpu regs{};
    // Observed in NitroSDK's OSThreadInfo list/current (not serialized in savestates; rebuilt
    // on load). Standalone OSContexts outside OSThreadInfo keep false and are never auto-reaped.
    bool managed_thread = false;
};

// Keyed by the guest address of the OSContext.
std::unordered_map<uint32_t, SavedContext> g_contexts;

constexpr size_t kMaxThreadWalk = 256;
constexpr size_t kMaxRetiredFibers = 128;

// Reads an aligned guest 32-bit word only from mapped RAM/TCM pages (never logs unmapped reads).
bool try_rd32(uint32_t addr, uint32_t& out) {
    if ((addr & 3u) != 0) return false;
    const uint8_t* page = g_read_pages[addr >> 12];
    if (!page) return false;
    out = load32(page + (addr & 0xFFFu));
    return true;
}

// Collects live OSThread addresses from NitroSDK OSThreadInfo when initialized and well-formed.
bool collect_live_os_threads(uint32_t (&live)[kMaxThreadWalk + 1], size_t& count) {
    count = 0;
    uint32_t info = 0;
    if (!try_rd32(NTR_ITCM_THREAD_INFO_POOL, info) || info == 0 || info > ~uint32_t(0) - kInfoList) return false;
    uint32_t head = 0, current = 0;
    if (!try_rd32(info + kInfoList, head) || !try_rd32(info + kInfoCurrent, current)) return false;
    if (head == 0 && current == 0) return false;
    if (current != 0) live[count++] = current;
    uint32_t t = head;
    for (size_t steps = 0; t != 0 && steps < kMaxThreadWalk; ++steps) {
        live[count++] = t;
        if (t > ~uint32_t(0) - kThreadNext) return false;
        uint32_t next = 0;
        if (!try_rd32(t + kThreadNext, next)) return false;
        t = next;
    }
    return t == 0;  // reject cyclic or overlong lists
}

bool is_in_os_thread_info(uint32_t ctx) {
    uint32_t info = 0;
    if (!try_rd32(NTR_ITCM_THREAD_INFO_POOL, info) || info == 0 || info > ~uint32_t(0) - kInfoList) return false;
    uint32_t current = 0;
    if (try_rd32(info + kInfoCurrent, current) && current == ctx) return true;
    uint32_t t = 0;
    if (!try_rd32(info + kInfoList, t)) return false;
    for (size_t steps = 0; t != 0 && steps < kMaxThreadWalk; ++steps) {
        if (t == ctx) return true;
        if (t > ~uint32_t(0) - kThreadNext) return false;
        uint32_t next = 0;
        if (!try_rd32(t + kThreadNext, next)) return false;
        t = next;
    }
    return false;
}

void destroy_if_unused(Fiber* f) {
    if (!f || f == fiber_current() || task_uses_fiber(f)) return;
    for (const auto& item : g_contexts) {
        if (item.second.fiber == f) return;
    }
    fiber_destroy(f);
}

// Reclaims entries and host fibers of NitroSDK OSThreads that have exited (OS_ExitThread /
// OS_DestroyThread) and been unlinked from OSThreadInfo, preventing fiber pool exhaustion when
// short-lived threads are allocated at distinct guest addresses over long sessions.
void reap_terminated_threads() {
    if (g_contexts.empty()) return;
    uint32_t live[kMaxThreadWalk + 1];
    size_t live_count = 0;
    if (!collect_live_os_threads(live, live_count)) return;
    auto is_live = [&](uint32_t ctx) {
        for (size_t i = 0; i < live_count; ++i) {
            if (live[i] == ctx) return true;
        }
        return false;
    };
    Fiber* retired[kMaxRetiredFibers];
    size_t retired_count = 0;
    for (auto it = g_contexts.begin(); it != g_contexts.end();) {
        if (is_live(it->first)) {
            it->second.managed_thread = true;
            ++it;
            continue;
        }
        if (!it->second.managed_thread) {
            ++it;
            continue;
        }
        Fiber* const f = it->second.fiber;
        if (f == fiber_current() || task_uses_fiber(f)) {
            ++it;
            continue;
        }
        bool seen = false;
        for (size_t i = 0; i < retired_count; ++i) {
            if (retired[i] == f) {
                seen = true;
                break;
            }
        }
        if (!seen) {
            if (retired_count >= kMaxRetiredFibers) {
                ++it;
                continue;
            }
            retired[retired_count++] = f;
        }
        it = g_contexts.erase(it);
    }
    for (size_t i = 0; i < retired_count; ++i) destroy_if_unused(retired[i]);
}

void mark_managed_threads() {
    uint32_t live[kMaxThreadWalk + 1];
    size_t live_count = 0;
    if (!collect_live_os_threads(live, live_count)) return;
    for (size_t i = 0; i < live_count; ++i) {
        auto it = g_contexts.find(live[i]);
        if (it != g_contexts.end()) it->second.managed_thread = true;
    }
}

bool thread_logging() {
    static const bool logging = std::getenv("NTR_LOG_THREAD") != nullptr;  // asked at every thread switch
    return logging;
}

void load_registers(Cpu& c, const Cpu& snapshot) {
    cpsr_write(c, cpsr_read(snapshot), 0xFFFFFFFF);
    c = snapshot;
}

// First code run on the fiber of a context prepared by OS_InitContext.
void fresh_thread_main(void* arg) {
    // Reclaim any fiber whose thread just exited directly into this fresh thread.
    reap_terminated_threads();
    const uint32_t ctx = uint32_t(reinterpret_cast<uintptr_t>(arg));
    Cpu& c = cpu();
    cpsr_write(c, rd32(ctx + kCtxCpsr), 0xFFFFFFFF);
    for (int r = 0; r < 13; r++) c.r[r] = rd32(ctx + kCtxGpr + r * 4);
    c.r[13] = rd32(ctx + kCtxSp);
    c.r[14] = rd32(ctx + kCtxLr);
    uint32_t start = rd32(ctx + kCtxPcPlus4) - 4;
    const bool thumb = (rd32(ctx + kCtxCpsr) & 0x20) != 0;
    if (thumb) start |= 1;
    const uint32_t on_return = c.r[14];
    NTR_LOG("[thread] context %08X starts at %08X\n", ctx, start);
    call_address(c, start);
    // The thread function returned: continue at the lr OS_CreateThread prepared.
    call_address(c, on_return);
    unhandled(c, on_return, "thread exit routine returned");
}

// Guest pointers the original IRQ handler loads from its literal pool.
uint32_t os_irq_table() { return rd32(NTR_ITCM_IRQ_TABLE_POOL); }          // OS_IRQTable (DTCM)
uint32_t os_irq_sleep_queue() { return rd32(NTR_ITCM_IRQ_QUEUE_POOL); }    // OS_WaitIrq sleepers
uint32_t os_thread_info() { return rd32(NTR_ITCM_THREAD_INFO_POOL); }      // OSThreadInfo

// Makes every OS_WaitIrq sleeper ready; returns true if there was any.
bool wake_irq_sleepers(uint32_t queue) {
    uint32_t thread = rd32(queue);
    if (!thread) return false;
    do {
        wr32(thread + kThreadState, kStateReady);
        wr32(thread + kThreadQueue, 0);
        wr32(thread + kThreadQueue + 4, 0);
        const uint32_t following = rd32(thread + kThreadLink);
        wr32(thread + kThreadLink, 0);
        thread = following;
    } while (thread);
    wr32(queue, 0);
    wr32(queue + 4, 0);
    return true;
}

// Equivalent of OS_IrqHandler_ThreadSwitch: wake the IRQ sleepers, then, if a reschedule
// was requested, run the first ready thread in priority order.
void reschedule_after_irq(Cpu& c) {
    const uint32_t queue = os_irq_sleep_queue();
    const uint32_t info = os_thread_info();
    if (wake_irq_sleepers(queue)) wr16(info + kInfoRescheduleFlag, 1);

    if (rd16(info + kInfoRescheduleFlag) == 0) return;
    wr16(info + kInfoRescheduleFlag, 0);

    uint32_t target = rd32(info + kInfoList);
    while (target != 0 && rd16(target + kThreadState) != kStateReady) target = rd32(target + kThreadNext);
    const uint32_t running = rd32(info + kInfoCurrent);
    if (thread_logging()) NTR_LOG("[thread] irq switch %08X -> %08X\n", running, target);
    if (target == 0 || target == running) return;

    const uint32_t callback = rd32(info + kInfoSwitchCallback);
    if (callback != 0) {
        const Cpu before = c;
        c.r[0] = running;
        c.r[1] = target;
        call_address(c, callback);
        c = before;
    }
    wr32(info + kInfoCurrent, target);

    // The interrupted thread continues from here once its context is loaded again.
    SavedContext& mine = g_contexts[running];
    mine.fiber = fiber_current();
    mine.regs = c;
    mine.managed_thread = true;
    irq_leave_for_switch();
    c.r[0] = target;
    hle_os_load_context(c, nullptr);
    irq_resume_after_switch();
}

}  // namespace

// OS_SaveContext(OSContext* ctx): 0 on the direct return, 1 when resumed by a load.
void hle_os_save_context(Cpu& c, GuestFn) {
    const uint32_t ctx = c.r[0];
    if (thread_logging()) NTR_LOG("[thread] save %08X\n", ctx);
    SavedContext& entry = g_contexts[ctx];
    entry.fiber = fiber_current();
    entry.regs = c;
    entry.regs.r[0] = 1;
    if (!entry.managed_thread && is_in_os_thread_info(ctx)) entry.managed_thread = true;
    // Mirror the registers into the guest structure for code that reads it.
    wr32(ctx + kCtxCpsr, cpsr_read(c));
    for (int r = 0; r < 13; r++) wr32(ctx + kCtxGpr + r * 4, c.r[r]);
    wr32(ctx + kCtxGpr, 1);  // saved r0 is the value seen on resume
    wr32(ctx + kCtxSp, c.r[13]);
    wr32(ctx + kCtxLr, c.r[14]);
    c.r[0] = 0;
}

// OS_LoadContext(OSContext* ctx): control never comes back to the calling thread here.
void hle_os_load_context(Cpu& c, GuestFn) {
    const uint32_t ctx = c.r[0];
    if (thread_logging()) NTR_LOG("[thread] load %08X\n", ctx);
    const auto found = g_contexts.find(ctx);
    if (found != g_contexts.end()) {
        if (!found->second.managed_thread && is_in_os_thread_info(ctx)) found->second.managed_thread = true;
        const SavedContext target = found->second;
        load_registers(c, target.regs);
        fiber_switch(target.fiber);
        reap_terminated_threads();
        return;
    }
    reap_terminated_threads();
    const bool managed = is_in_os_thread_info(ctx);
    SavedContext& fresh = g_contexts[ctx];
    fresh.managed_thread = managed;
    fresh.fiber = fiber_create(fresh_thread_main, reinterpret_cast<void*>(uintptr_t(ctx)), kThreadFiberStack);
    fiber_switch(fresh.fiber);
    reap_terminated_threads();
}

// OS_IrqHandler: services the lowest pending enabled IRQ through OS_IRQTable, then does
// the work of OS_IrqHandler_ThreadSwitch.
void hle_os_irq_handler(Cpu& c, GuestFn) {
    uint8_t* const regs = memory().io.data();
    const uint32_t ime = load32(regs + 0x208);
    if ((ime & 1) == 0) return;
    const uint32_t active = load32(regs + 0x210) & load32(regs + 0x214);
    if (active == 0) return;
    const uint32_t irq = uint32_t(__builtin_ctz(active));
    store32(regs + 0x214, load32(regs + 0x214) & ~(1u << irq));  // acknowledge in IF
    call_address(c, rd32(os_irq_table() + irq * 4));
    reschedule_after_irq(c);
}

// OS_InitContext(ctx, func, stack): a recycled OSThread gets a brand-new fiber. Its
// previous fiber (thread finished or destroyed) is freed unless something still uses it.
void hle_os_init_context(Cpu& c, GuestFn orig) {
    reap_terminated_threads();
    const auto found = g_contexts.find(c.r[0]);
    if (found != g_contexts.end()) {
        Fiber* const previous = found->second.fiber;
        g_contexts.erase(found);
        destroy_if_unused(previous);
    }
    orig(c);
}

void thread_state(StateIo& io) {
    io.section("THRD");
    uint32_t count = uint32_t(g_contexts.size());
    io.value(count);
    if (!io.loading()) {
        // By context address: the map's own order depends on how it was filled, which a load
        // does not repeat, and a state saved again right after a load must be the same bytes.
        std::vector<std::pair<uint32_t, SavedContext*>> sorted;
        sorted.reserve(g_contexts.size());
        for (auto& item : g_contexts) sorted.emplace_back(item.first, &item.second);
        std::sort(sorted.begin(), sorted.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
        for (auto& [address, context] : sorted) {
            uint32_t ctx = address;
            int32_t fiber = fiber_index(context->fiber);
            io.value(ctx);
            io.value(fiber);
            io.value(context->regs);
        }
        return;
    }
    g_contexts.clear();
    for (uint32_t n = 0; n < count && io.ok(); n++) {
        uint32_t ctx = 0;
        int32_t fiber = -1;
        SavedContext entry;
        io.value(ctx);
        io.value(fiber);
        io.value(entry.regs);
        entry.fiber = fiber_at(fiber);
        if (!entry.fiber) return io.fail("thread without a fiber");
        g_contexts[ctx] = entry;
    }
    if (io.ok()) mark_managed_threads();
}

}  // namespace ntr
