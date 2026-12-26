// Cooperative fibers with our own context switch.
//
// Switching away from a fiber pushes its callee-saved registers onto its own stack and
// records the resulting stack pointer in its Fiber; switching back pops them. All fiber
// stacks are carved out of one region reserved at a fixed virtual address, which lets a
// savestate (savestate.cpp) store the live part of each stack and later write it back to the
// very same addresses, in this process or in another run of the same executable. The game's
// executable is linked at a fixed base on PCs; where it cannot be (Android loads the game as a
// library), a savestate records where the
// game's image was, and loading it in another run moves every word of the saved stacks that
// pointed into the old image by the distance the image moved (relocate_into_image): return
// addresses, and pointers to the game's globals. The OS thread's original stack serves
// as the main fiber and is never part of a savestate; the game itself always runs on fibers
// from the region.
//
// On Windows the stack bounds in the thread information block are swapped along with the
// fiber, as SwitchToFiber does, because exception dispatch validates frames against them.
#include "fiber.h"

#include <algorithm>
#include <cstdlib>
#include <cstring>

#ifdef _WIN32
#include <windows.h>
#else
#include <sys/mman.h>
#if defined(__linux__)
#include <dlfcn.h>
#include <link.h>
#elif defined(__APPLE__)
#include <dlfcn.h>
#include <mach-o/dyld.h>
#include <mach-o/loader.h>
#endif
#if defined(__SANITIZE_ADDRESS__)  // gcc -fsanitize=address
#include <sanitizer/asan_interface.h>
#endif
#ifndef MAP_FIXED_NOREPLACE
// macOS has no such flag: the address is then a hint, honoured whenever it is free.
#define MAP_FIXED_NOREPLACE 0
#endif
#endif

#include "runtime.h"

extern "C" {
// Saves the current context on the current stack, stores the stack pointer in *save_sp,
// then resumes the context saved at load_sp.
void ntr_fiber_swap(void** save_sp, void* load_sp);
// First code a new fiber runs: passes the Fiber, parked in a callee-saved register by
// fiber_create, to ntr_fiber_main.
void ntr_fiber_start();
void ntr_fiber_main(ntr::Fiber* f);
#ifdef _WIN32
// The handler at the bottom of every fiber's stack. Windows calls the program's own
// (SetUnhandledExceptionFilter) from the bottom of a thread's stack only: without this one, a
// crash in the game's code closed the window and left no word in the log.
int ntr_fiber_fault(EXCEPTION_RECORD* record, void*, CONTEXT* context, void*) {
    // Not a crash: the compilers' C++ exceptions (nobody catches them: std::terminate reports), and unwinding.
    const bool cxx = (record->ExceptionCode & 0xE0FFFFFF) == 0x20474343 || record->ExceptionCode == 0xE06D7363;
    const bool fatal = (record->ExceptionCode & 0xC0000000) == 0xC0000000 && !(record->ExceptionCode & 0x20000000);
    if (!cxx && fatal && !(record->ExceptionFlags & (EXCEPTION_UNWINDING | EXCEPTION_EXIT_UNWIND)))
        ntr::diag_fatal_exception(record, context);
    return ExceptionContinueSearch;
}
#endif
}

// Symbol spelling for the assembler: Mach-O prefixes C names with an underscore, and only
// ELF understands .type / .size.
#ifdef __APPLE__
#define FIBER_ASM_NAME(sym) "_" #sym
#define FIBER_ASM_ELF_ONLY(directive) ""
#else
#define FIBER_ASM_NAME(sym) #sym
#define FIBER_ASM_ELF_ONLY(directive) directive
#endif

#ifdef _WIN32
// Microsoft x64 ABI. Saved frame, from the stack pointer up (232 bytes, then the return
// address):
//   0..159  xmm6-xmm15     160 MXCSR     164 x87 control word
//   168 r15  176 r14  184 r13  192 r12  200 rsi  208 rdi  216 rbx  224 rbp
asm(R"(
    .text
    .def ntr_fiber_swap; .scl 2; .type 32; .endef
    .globl ntr_fiber_swap
    .p2align 4
ntr_fiber_swap:
    subq $232, %rsp
    movq %rbp, 224(%rsp)
    movq %rbx, 216(%rsp)
    movq %rdi, 208(%rsp)
    movq %rsi, 200(%rsp)
    movq %r12, 192(%rsp)
    movq %r13, 184(%rsp)
    movq %r14, 176(%rsp)
    movq %r15, 168(%rsp)
    fnstcw 164(%rsp)
    stmxcsr 160(%rsp)
    movdqu %xmm15, 144(%rsp)
    movdqu %xmm14, 128(%rsp)
    movdqu %xmm13, 112(%rsp)
    movdqu %xmm12, 96(%rsp)
    movdqu %xmm11, 80(%rsp)
    movdqu %xmm10, 64(%rsp)
    movdqu %xmm9, 48(%rsp)
    movdqu %xmm8, 32(%rsp)
    movdqu %xmm7, 16(%rsp)
    movdqu %xmm6, 0(%rsp)
    movq %rsp, (%rcx)

    movq %rdx, %rsp
    movdqu 0(%rsp), %xmm6
    movdqu 16(%rsp), %xmm7
    movdqu 32(%rsp), %xmm8
    movdqu 48(%rsp), %xmm9
    movdqu 64(%rsp), %xmm10
    movdqu 80(%rsp), %xmm11
    movdqu 96(%rsp), %xmm12
    movdqu 112(%rsp), %xmm13
    movdqu 128(%rsp), %xmm14
    movdqu 144(%rsp), %xmm15
    ldmxcsr 160(%rsp)
    fldcw 164(%rsp)
    movq 168(%rsp), %r15
    movq 176(%rsp), %r14
    movq 184(%rsp), %r13
    movq 192(%rsp), %r12
    movq 200(%rsp), %rsi
    movq 208(%rsp), %rdi
    movq 216(%rsp), %rbx
    movq 224(%rsp), %rbp
    addq $232, %rsp
    retq

    .def ntr_fiber_start; .scl 2; .type 32; .endef
    .globl ntr_fiber_start
    .p2align 4
    .seh_proc ntr_fiber_start
ntr_fiber_start:
    subq $32, %rsp
    .seh_stackalloc 32
    .seh_endprologue
    movq %rbx, %rcx
    callq ntr_fiber_main
    ud2
    .seh_handler ntr_fiber_fault, @except
    .seh_endproc
)");
#elif defined(__aarch64__)
// AAPCS64 (Linux, Android, macOS). Saved frame of 176 bytes, keeping sp 16-byte aligned:
//   0 x19/x20  16 x21/x22  32 x23/x24  48 x25/x26  64 x27/x28  80 x29/x30
//   96 d8/d9  112 d10/d11  128 d12/d13  144 d14/d15  160 FPCR
// The return goes through x30, so a new fiber has ntr_fiber_start there and its Fiber in x19.
asm(R"(
    .text
    .globl )" FIBER_ASM_NAME(ntr_fiber_swap) R"(
    .p2align 4
)" FIBER_ASM_NAME(ntr_fiber_swap) R"(:
    sub sp, sp, #176
    stp x29, x30, [sp, #80]
    stp x27, x28, [sp, #64]
    stp x25, x26, [sp, #48]
    stp x23, x24, [sp, #32]
    stp x21, x22, [sp, #16]
    stp x19, x20, [sp, #0]
    stp d14, d15, [sp, #144]
    stp d12, d13, [sp, #128]
    stp d10, d11, [sp, #112]
    stp d8, d9, [sp, #96]
    mrs x10, fpcr
    str x10, [sp, #160]
    mov x10, sp
    str x10, [x0]

    mov sp, x1
    ldr x10, [sp, #160]
    msr fpcr, x10
    ldp d8, d9, [sp, #96]
    ldp d10, d11, [sp, #112]
    ldp d12, d13, [sp, #128]
    ldp d14, d15, [sp, #144]
    ldp x19, x20, [sp, #0]
    ldp x21, x22, [sp, #16]
    ldp x23, x24, [sp, #32]
    ldp x25, x26, [sp, #48]
    ldp x27, x28, [sp, #64]
    ldp x29, x30, [sp, #80]
    add sp, sp, #176
    ret

    .globl )" FIBER_ASM_NAME(ntr_fiber_start) R"(
    .p2align 4
)" FIBER_ASM_NAME(ntr_fiber_start) R"(:
    mov x0, x19
    bl )" FIBER_ASM_NAME(ntr_fiber_main) R"(
    brk #0
)");
#else
// System V x86-64 (Linux, macOS). Saved frame, from the stack pointer up (56 bytes, then
// the return address):
//   0 MXCSR  4 x87 control word  8 r15  16 r14  24 r13  32 r12  40 rbx  48 rbp
asm(R"(
    .text
    .globl )" FIBER_ASM_NAME(ntr_fiber_swap) R"(
)" FIBER_ASM_ELF_ONLY(".type ntr_fiber_swap, @function") R"(
    .p2align 4
)" FIBER_ASM_NAME(ntr_fiber_swap) R"(:
    subq $56, %rsp
    movq %rbp, 48(%rsp)
    movq %rbx, 40(%rsp)
    movq %r12, 32(%rsp)
    movq %r13, 24(%rsp)
    movq %r14, 16(%rsp)
    movq %r15, 8(%rsp)
    fnstcw 4(%rsp)
    stmxcsr 0(%rsp)
    movq %rsp, (%rdi)

    movq %rsi, %rsp
    ldmxcsr 0(%rsp)
    fldcw 4(%rsp)
    movq 8(%rsp), %r15
    movq 16(%rsp), %r14
    movq 24(%rsp), %r13
    movq 32(%rsp), %r12
    movq 40(%rsp), %rbx
    movq 48(%rsp), %rbp
    addq $56, %rsp
    retq
)" FIBER_ASM_ELF_ONLY(".size ntr_fiber_swap, .-ntr_fiber_swap") R"(

    .globl )" FIBER_ASM_NAME(ntr_fiber_start) R"(
)" FIBER_ASM_ELF_ONLY(".type ntr_fiber_start, @function") R"(
    .p2align 4
)" FIBER_ASM_NAME(ntr_fiber_start) R"(:
    movq %rbx, %rdi
    callq )" FIBER_ASM_NAME(ntr_fiber_main) R"(
    ud2
)" FIBER_ASM_ELF_ONLY(".size ntr_fiber_start, .-ntr_fiber_start") R"(
)");
#endif

namespace ntr {

struct Fiber {
    void* sp = nullptr;        // saved stack pointer while the fiber is not running
    uint8_t* stack = nullptr;  // lowest address of its kFiberStackSize bytes; null for the main fiber
    void (*entry)(void*) = nullptr;
    void* arg = nullptr;
    bool used = false;       // the slot holds a live fiber
    bool committed = false;  // its stack pages are backed by memory
#ifdef _WIN32
    void* tib_base = nullptr;  // StackBase / StackLimit to install while it runs
    void* tib_limit = nullptr;
#endif
};

namespace {

constexpr int kFiberCount = 128;
constexpr size_t kGuardSize = 64u << 10;  // inaccessible pages under every stack catch overflows
constexpr size_t kSlotStride = kGuardSize + kFiberStackSize;
#if defined(__aarch64__)
// 256 GiB fits in the 39-bit (512 GiB) user address space many ARM64 phones have.
constexpr uintptr_t kPreferredBase = 0x4000000000ull;
#else
// 32 TiB is unused on both Windows and Linux.
constexpr uintptr_t kPreferredBase = 0x200000000000ull;
#endif

// Shape of the frame ntr_fiber_swap pops (see the layouts above): its size, and where the
// register that hands the Fiber to ntr_fiber_start sits (rbx, or x19 on ARM64).
#ifdef _WIN32
constexpr size_t kInitFrameSize = 232;
constexpr size_t kInitFiberSlot = 216;
constexpr size_t kMinFrameSize = kInitFrameSize + 8;  // saved registers + return address
constexpr uintptr_t kSpAlign = 8;
#elif defined(__aarch64__)
constexpr size_t kInitFrameSize = 176;
constexpr size_t kInitFiberSlot = 0;
constexpr size_t kInitLinkSlot = 88;  // x30
constexpr size_t kMinFrameSize = kInitFrameSize;
constexpr uintptr_t kSpAlign = 16;
#else
constexpr size_t kInitFrameSize = 56;
constexpr size_t kInitFiberSlot = 40;
constexpr size_t kMinFrameSize = kInitFrameSize + 8;  // saved registers + return address
constexpr uintptr_t kSpAlign = 8;
#endif

Fiber g_thread_fiber;  // the OS thread's own stack
Fiber g_pool[kFiberCount];
Fiber* g_running = nullptr;
uint8_t* g_stacks_base = nullptr;

void* reserve_address_space(size_t bytes) {
#ifdef _WIN32
    void* where = VirtualAlloc(reinterpret_cast<void*>(kPreferredBase), bytes, MEM_RESERVE, PAGE_NOACCESS);
    if (where == nullptr) where = VirtualAlloc(nullptr, bytes, MEM_RESERVE, PAGE_NOACCESS);
    return where;
#else
    const int flags = MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE;
    void* where = mmap(reinterpret_cast<void*>(kPreferredBase), bytes, PROT_NONE, flags | MAP_FIXED_NOREPLACE, -1, 0);
    if (where == MAP_FAILED) where = mmap(nullptr, bytes, PROT_NONE, flags, -1, 0);
    return where == MAP_FAILED ? nullptr : where;
#endif
}

void setup_stack_region() {
    const size_t bytes = kFiberCount * kSlotStride;
    void* where = reserve_address_space(bytes);
    if (where == nullptr) {
        NTR_LOG("[fiber] cannot reserve %zu MiB for the fiber stacks\n", bytes >> 20);
        std::abort();
    }
    g_stacks_base = static_cast<uint8_t*>(where);
    if (reinterpret_cast<uintptr_t>(where) != kPreferredBase) {
        NTR_LOG("[fiber] stacks at %p instead of %p: savestates only load in this session\n", where,
                reinterpret_cast<void*>(kPreferredBase));
    }
    // Each slot: the guard first, then the stack above it.
    for (int slot = 0; slot < kFiberCount; ++slot) g_pool[slot].stack = g_stacks_base + slot * kSlotStride + kGuardSize;
}

// Backs a slot's stack with memory, the first time it is used; it stays backed afterwards.
void ensure_committed(Fiber& fiber) {
    if (fiber.committed) return;
#ifdef _WIN32
    const bool ok = VirtualAlloc(fiber.stack, kFiberStackSize, MEM_COMMIT, PAGE_READWRITE) != nullptr;
    fiber.tib_base = fiber.stack + kFiberStackSize;
    fiber.tib_limit = fiber.stack;
#else
    const bool ok = mprotect(fiber.stack, kFiberStackSize, PROT_READ | PROT_WRITE) == 0;
#endif
    if (!ok) {
        NTR_LOG("[fiber] cannot commit a fiber stack\n");
        std::abort();
    }
    fiber.committed = true;
}

uint8_t* stack_end(const Fiber& fiber) { return fiber.stack + kFiberStackSize; }

template <class T>
void put(uint8_t* at, T value) {
    std::memcpy(at, &value, sizeof value);
}

// Lays out, at the top of the fiber's stack, the frame ntr_fiber_swap expects, so that the
// first switch to the fiber "returns" into ntr_fiber_start with all registers zero, the
// Fiber in the hand-over register, default floating-point control state, and a 16-byte
// aligned stack. Returns the stack pointer to record.
void* build_initial_frame(Fiber& fiber) {
    Fiber* const self = &fiber;
    void (*const start)() = ntr_fiber_start;
#if defined(__aarch64__)
    uint8_t* frame = stack_end(fiber) - kInitFrameSize;
    std::memset(frame, 0, kInitFrameSize);  // FPCR 0: round to nearest, no traps
    put(frame + kInitFiberSlot, self);
    put(frame + kInitLinkSlot, start);
#else
    // 16 bytes of zeros at the very top: ntr_fiber_start's own return address, which a crash's
    // exception dispatch reads (nothing there, past the stack, and it faulted in turn, for ever).
    std::memset(stack_end(fiber) - 16, 0, 16);
    uint8_t* return_slot = stack_end(fiber) - 16 - 8;
    uint8_t* frame = return_slot - kInitFrameSize;
    std::memset(frame, 0, kInitFrameSize);
#ifdef _WIN32
    put<uint32_t>(frame + 160, 0x1F80);  // MXCSR: all exceptions masked
    put<uint16_t>(frame + 164, 0x037F);  // x87: all exceptions masked, extended precision
#else
    put<uint32_t>(frame + 0, 0x1F80);
    put<uint16_t>(frame + 4, 0x037F);
#endif
    put(frame + kInitFiberSlot, self);
    put(return_slot, start);
#endif
    return frame;
}

}  // namespace

}  // namespace ntr

extern "C" void ntr_fiber_main(ntr::Fiber* f) {
    f->entry(f->arg);
    std::abort();  // an entry function returning has nowhere to go
}

namespace ntr {

Fiber* fiber_init_main() {
    if (g_stacks_base == nullptr) setup_stack_region();
    g_running = &g_thread_fiber;
    return g_running;
}

Fiber* fiber_create(void (*entry)(void*), void* arg, size_t stack_size) {
    if (stack_size > kFiberStackSize) {
        NTR_LOG("[fiber] stack of %zu bytes requested; the limit is %zu\n", stack_size, kFiberStackSize);
        std::abort();
    }
    for (Fiber& fiber : g_pool) {
        if (fiber.used) continue;
        ensure_committed(fiber);
        fiber.used = true;
        fiber.entry = entry;
        fiber.arg = arg;
        fiber.sp = build_initial_frame(fiber);
        return &fiber;
    }
    NTR_LOG("[fiber] all %d fibers are in use\n", kFiberCount);
    std::abort();
}

void fiber_switch(Fiber* to) {
    Fiber* const from = g_running;
    if (to == from) return;
    g_running = to;
#ifdef _WIN32
    auto* tib = reinterpret_cast<NT_TIB*>(NtCurrentTeb());
    from->tib_base = tib->StackBase;
    from->tib_limit = tib->StackLimit;
    tib->StackBase = to->tib_base;
    tib->StackLimit = to->tib_limit;
#endif
    ntr_fiber_swap(&from->sp, to->sp);
}

void fiber_destroy(Fiber* f) {
    // The slot keeps its committed stack for whichever fiber takes it next.
    if (f != nullptr && f != &g_thread_fiber) f->used = false;
}

Fiber* fiber_current() { return g_running; }

uintptr_t fiber_stack_top(uintptr_t sp) {
    const uintptr_t base = reinterpret_cast<uintptr_t>(g_stacks_base);
    if (base == 0 || sp < base || sp >= base + kFiberCount * kSlotStride) return 0;
    const uintptr_t slot = (sp - base) / kSlotStride;
    if (!g_pool[slot].committed || sp < base + slot * kSlotStride + kGuardSize) return 0;
    return base + (slot + 1) * kSlotStride;
}

int fiber_index(const Fiber* f) {
    if (f == nullptr) return -1;
    if (f == &g_thread_fiber) return -2;
    return int(f - g_pool);
}

Fiber* fiber_at(int index) {
    if (index == -2) return &g_thread_fiber;
    if (index < 0 || index >= kFiberCount) return nullptr;
    return g_pool[index].used ? &g_pool[index] : nullptr;
}

uintptr_t fiber_region() { return reinterpret_cast<uintptr_t>(g_stacks_base); }

namespace {

// Where the game's image (the executable, or libmain.so on Android) is loaded: the address of
// its first byte and the size of all its segments. A size of 0 where it cannot move between
// runs (an executable linked at a fixed address, Windows).
struct ImageRange {
    uintptr_t base = 0, size = 0;
};

ImageRange image_range() {
    static const ImageRange range = [] {
        ImageRange r;
#if defined(__linux__)
        Dl_info info{};
        if (dladdr(reinterpret_cast<void*>(&fiber_region), &info) && info.dli_fbase) {
            r.base = reinterpret_cast<uintptr_t>(info.dli_fbase);
            // A position-independent image's load bias is where it starts; a fixed-address
            // executable has a bias of 0 and matches nothing here.
            dl_iterate_phdr(
                [](dl_phdr_info* i, size_t, void* data) {
                    auto* want = static_cast<ImageRange*>(data);
                    if (i->dlpi_addr != want->base) return 0;
                    uintptr_t end = 0;
                    for (int k = 0; k < i->dlpi_phnum; k++) {
                        const auto& ph = i->dlpi_phdr[k];
                        if (ph.p_type == PT_LOAD) end = std::max<uintptr_t>(end, ph.p_vaddr + ph.p_memsz);
                    }
                    want->size = end;
                    return 1;
                },
                &r);
        }
#elif defined(__APPLE__)
        Dl_info info{};
        if (dladdr(reinterpret_cast<void*>(&fiber_region), &info) && info.dli_fbase) {
            const uint32_t count = _dyld_image_count();
            for (uint32_t idx = 0; idx < count; ++idx) {
                const mach_header* hdr = _dyld_get_image_header(idx);
                if (reinterpret_cast<const void*>(hdr) != info.dli_fbase) continue;
                if (hdr->magic != MH_MAGIC_64) break;
                const intptr_t slide = _dyld_get_image_vmaddr_slide(idx);
                const auto* hdr64 = reinterpret_cast<const mach_header_64*>(hdr);
                const uint8_t* cmd_ptr = reinterpret_cast<const uint8_t*>(hdr64 + 1);
                uintptr_t min_addr = ~uintptr_t(0);
                uintptr_t max_addr = 0;
                for (uint32_t c = 0; c < hdr64->ncmds; ++c) {
                    const auto* lc = reinterpret_cast<const load_command*>(cmd_ptr);
                    if (lc->cmdsize < sizeof(load_command)) break;
                    if (lc->cmd == LC_SEGMENT_64 && lc->cmdsize >= sizeof(segment_command_64)) {
                        const auto* seg = reinterpret_cast<const segment_command_64*>(cmd_ptr);
                        if (std::strcmp(seg->segname, "__PAGEZERO") != 0 && seg->vmsize > 0) {
                            const uintptr_t seg_start = uintptr_t(seg->vmaddr) + uintptr_t(slide);
                            const uintptr_t seg_end = seg_start + uintptr_t(seg->vmsize);
                            if (seg_end > seg_start) {
                                min_addr = std::min(min_addr, seg_start);
                                max_addr = std::max(max_addr, seg_end);
                            }
                        }
                    }
                    cmd_ptr += lc->cmdsize;
                }
                if (max_addr > min_addr) {
                    r.base = min_addr;
                    r.size = max_addr - min_addr;
                }
                break;
            }
        }
#endif
        return r;
    }();
    return range;
}

}  // namespace

uintptr_t fiber_image_base() { return image_range().base; }

uint64_t relocate_into_image(uint64_t value, uintptr_t old_base, uintptr_t size) {
    if (value < old_base || value - old_base >= size) return value;
    return value - old_base + image_range().base;
}

// Section "FIBR": for each slot a used byte and, for the used ones, the entry, the argument
// and the stack pointer (64 bits each), followed by the stack from that pointer to its top.
// Savestates are taken from the main fiber, so every pooled fiber is suspended here.
void fiber_state(StateIo& io) {
    io.section("FIBR");
    if (!io.ok()) return;
    const bool loading = io.loading();
    // Where the image was: words of the stacks that pointed into it move with it.
    uint64_t image_base = image_range().base, image_size = image_range().size;
    io.value(image_base);
    io.value(image_size);
    if (!io.ok()) return;
    const bool moved = loading && image_size != 0 && image_base != image_range().base;
    if (moved) {
        if (image_size != image_range().size) {
            io.fail("saved by another build of the game");
            return;
        }
        NTR_LOG("[fiber] the game's image moved by %+lld bytes since the savestate: its pointers follow\n",
                (long long)(image_range().base - image_base));
    }
    for (Fiber& fiber : g_pool) {
        uint8_t in_use = fiber.used ? 1 : 0;
        io.value(in_use);
        if (!io.ok()) return;
        if (loading) {
            fiber.used = false;
            if (in_use > 1) {
                io.fail("corrupt fiber flag");
                return;
            }
        }
        if (in_use == 0) continue;

        uint64_t entry = reinterpret_cast<uintptr_t>(fiber.entry);
        uint64_t arg = reinterpret_cast<uintptr_t>(fiber.arg);
        uint64_t sp = reinterpret_cast<uintptr_t>(fiber.sp);
        io.value(entry);
        io.value(arg);
        io.value(sp);
        if (!io.ok()) return;
        if (loading) {
            if (fiber.stack == nullptr) {
                io.fail("fiber stack region uninitialized");
                return;
            }
            const uintptr_t lo = reinterpret_cast<uintptr_t>(fiber.stack);
            const uintptr_t hi = reinterpret_cast<uintptr_t>(stack_end(fiber));
            const bool inside = (sp & (kSpAlign - 1)) == 0 && sp >= lo && sp <= hi - kMinFrameSize;
            if (!inside) {
                io.fail("fiber stack pointer outside its stack");
                return;
            }
            ensure_committed(fiber);
            fiber.used = true;
            if (moved) entry = relocate_into_image(entry, image_base, image_size);
            fiber.entry = reinterpret_cast<void (*)(void*)>(uintptr_t(entry));
            fiber.arg = reinterpret_cast<void*>(uintptr_t(arg));
            fiber.sp = reinterpret_cast<void*>(uintptr_t(sp));
        }
        uint8_t* live = static_cast<uint8_t*>(fiber.sp);
#if defined(__SANITIZE_ADDRESS__)
        // The whole stack is copied, the guard zones the detector puts between its variables too.
        ASAN_UNPOISON_MEMORY_REGION(fiber.stack, size_t(stack_end(fiber) - static_cast<uint8_t*>(fiber.stack)));
#endif
        io.bytes(live, size_t(stack_end(fiber) - live));
        if (!io.ok()) {
            if (loading) fiber.used = false;
            return;
        }
        if (moved) {
            // Return addresses and saved registers are 8-byte aligned on the stack.
            for (uint8_t* at = live; at + 8 <= stack_end(fiber); at += 8) {
                uint64_t word;
                std::memcpy(&word, at, 8);
                const uint64_t moved_word = relocate_into_image(word, image_base, image_size);
                if (moved_word != word) std::memcpy(at, &moved_word, 8);
            }
        }
    }
}

}  // namespace ntr
