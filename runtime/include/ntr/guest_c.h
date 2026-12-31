// guest.h for generated code written in C (ntr-recomp --emit-c): the same CPU state, memory
// accesses and runtime services, for a compiler that has no C++ library, as on a phone
// (decision 0015). It includes nothing, so that compiler needs no system header either.
//
// The runtime does not know that the generated code is C: this header names the runtime's own
// C++ symbols (NTR_CXX), and a `Cpu&` parameter is passed as a pointer. Every helper below must
// do what its namesake in guest.h does; tools/tests/test_recomp_c.py runs both on the same
// routines and compares the results.
#pragma once

#ifdef __cplusplus
#error "guest_c.h is for C units; C++ units use guest.h"
#endif

#ifdef __clang__
#pragma clang diagnostic ignored "-Wparentheses-equality"  // if ((c->n == c->v)), reported in C only
#endif

typedef __INT8_TYPE__ int8_t;
typedef __INT16_TYPE__ int16_t;
typedef __INT32_TYPE__ int32_t;
typedef __INT64_TYPE__ int64_t;
typedef __UINT8_TYPE__ uint8_t;
typedef __UINT16_TYPE__ uint16_t;
typedef __UINT32_TYPE__ uint32_t;
typedef __UINT64_TYPE__ uint64_t;
#if __STDC_VERSION__ < 202311L
typedef _Bool bool;
#define nullptr ((void*)0)
#endif

#define NTR_UNLIKELY(x) __builtin_expect(!!(x), 0)

// The C++ name of something in namespace ntr. Cpu& is written RNS_3CpuE, GuestFn after it PFvS1_E.
#define NTR_STR2(x) #x
#define NTR_STR(x) NTR_STR2(x)
#define NTR_CXX(mangled) __asm__(NTR_STR(__USER_LABEL_PREFIX__) mangled)

// Same layout as ntr::Cpu (guest.h).
typedef struct Cpu {
    uint32_t r[16];
    uint32_t n, z, c, v, q;
    uint32_t mode;
    uint32_t thumb;
    uint32_t irq_off;
    uint32_t fiq_off;
    uint32_t spsr;
    int32_t budget;
} Cpu;

typedef void (*GuestFn)(Cpu*);

// --- memory -----------------------------------------------------------------

extern uint8_t* g_read_pages[1u << 20] NTR_CXX("_ZN3ntr12g_read_pagesE");
extern uint8_t* g_write_pages[1u << 20] NTR_CXX("_ZN3ntr13g_write_pagesE");

uint32_t slow_read32(uint32_t addr) NTR_CXX("_ZN3ntr11slow_read32Ej");
uint16_t slow_read16(uint32_t addr) NTR_CXX("_ZN3ntr11slow_read16Ej");
uint8_t slow_read8(uint32_t addr) NTR_CXX("_ZN3ntr10slow_read8Ej");
void slow_write32(uint32_t addr, uint32_t value) NTR_CXX("_ZN3ntr12slow_write32Ejj");
void slow_write16(uint32_t addr, uint16_t value) NTR_CXX("_ZN3ntr12slow_write16Ejt");
void slow_write8(uint32_t addr, uint8_t value) NTR_CXX("_ZN3ntr11slow_write8Ejh");

static inline uint8_t* ntr_page_ptr(uint8_t* const* pages, uint32_t addr) {
    uint8_t* page = pages[addr >> 12];
    return page ? page + (addr & 0xFFFu) : (uint8_t*)0;
}

static inline uint32_t rd32(uint32_t addr) {
    addr &= ~3u;
    uint8_t* p = ntr_page_ptr(g_read_pages, addr);
    if (p) {
        uint32_t value;
        __builtin_memcpy(&value, p, sizeof value);
        return value;
    }
    return slow_read32(addr);
}

static inline uint16_t rd16(uint32_t addr) {
    addr &= ~1u;
    uint8_t* p = ntr_page_ptr(g_read_pages, addr);
    if (p) {
        uint16_t value;
        __builtin_memcpy(&value, p, sizeof value);
        return value;
    }
    return slow_read16(addr);
}

static inline uint8_t rd8(uint32_t addr) {
    uint8_t* p = ntr_page_ptr(g_read_pages, addr);
    if (p) return *p;
    return slow_read8(addr);
}

static inline void wr32(uint32_t addr, uint32_t value) {
    addr &= ~3u;
    uint8_t* p = ntr_page_ptr(g_write_pages, addr);
    if (p) __builtin_memcpy(p, &value, sizeof value);
    else slow_write32(addr, value);
}

static inline void wr16(uint32_t addr, uint16_t value) {
    addr &= ~1u;
    uint8_t* p = ntr_page_ptr(g_write_pages, addr);
    if (p) __builtin_memcpy(p, &value, sizeof value);
    else slow_write16(addr, value);
}

static inline void wr8(uint32_t addr, uint8_t value) {
    uint8_t* p = ntr_page_ptr(g_write_pages, addr);
    if (p) *p = value;
    else slow_write8(addr, value);
}

static inline uint32_t ror32(uint32_t v, uint32_t s) {
    s &= 31;
    return (v >> s) | (v << ((32 - s) & 31));
}

static inline uint32_t ldr32(uint32_t addr) { return ror32(rd32(addr), (addr & 3) * 8); }

// --- arithmetic and flags ---------------------------------------------------

static inline void set_nz(Cpu* c, uint32_t res) {
    c->n = res >> 31;
    c->z = res == 0 ? 1 : 0;
}

static inline uint32_t ntr_add_flags(Cpu* c, uint32_t a, uint32_t b, uint32_t carry_in) {
    uint64_t sum = (uint64_t)a + (uint64_t)b + (uint64_t)carry_in;
    uint32_t res = (uint32_t)sum;
    c->c = (uint32_t)(sum >> 32);
    c->v = (((a ^ res) & (b ^ res)) >> 31) & 1;
    set_nz(c, res);
    return res;
}

// add_flags(c, a, b [, carry_in = 0]) and sub_flags(c, a, b [, carry_in = 1]): the carry in is
// optional, as in guest.h.
#define add_flags(c, a, ...) ntr_add_flags_(c, a, __VA_ARGS__, 0, 0)
#define ntr_add_flags_(c, a, b, carry_in, ...) ntr_add_flags(c, a, b, carry_in)
#define sub_flags(c, a, ...) ntr_sub_flags_(c, a, __VA_ARGS__, 1, 0)
#define ntr_sub_flags_(c, a, b, carry_in, ...) ntr_add_flags(c, a, ~(b), carry_in)

static inline uint32_t lsl_reg(uint32_t v, uint32_t s) {
    s &= 0xFF;
    return s < 32 ? v << s : 0;
}
static inline uint32_t lsr_reg(uint32_t v, uint32_t s) {
    s &= 0xFF;
    return s < 32 ? v >> s : 0;
}
static inline uint32_t asr_reg(uint32_t v, uint32_t s) {
    s &= 0xFF;
    return (uint32_t)((int32_t)v >> (s < 32 ? s : 31));
}
static inline uint32_t ror_reg(uint32_t v, uint32_t s) { return ror32(v, s & 0xFF); }

static inline uint32_t lsl_reg_c(Cpu* c, uint32_t v, uint32_t s) {
    s &= 0xFF;
    if (s == 0) return v;
    c->c = s <= 32 ? ((uint32_t)((uint64_t)v << s >> 32) & 1) : 0;
    return s < 32 ? v << s : 0;
}
static inline uint32_t lsr_reg_c(Cpu* c, uint32_t v, uint32_t s) {
    s &= 0xFF;
    if (s == 0) return v;
    c->c = s <= 32 ? (v >> (s - 1)) & 1 : 0;
    return s < 32 ? v >> s : 0;
}
static inline uint32_t asr_reg_c(Cpu* c, uint32_t v, uint32_t s) {
    s &= 0xFF;
    if (s == 0) return v;
    uint32_t n = s < 32 ? s : 32;
    c->c = (uint32_t)((int64_t)(int32_t)v >> (n - 1)) & 1;
    return (uint32_t)((int32_t)v >> (n < 32 ? n : 31));
}
static inline uint32_t ror_reg_c(Cpu* c, uint32_t v, uint32_t s) {
    s &= 0xFF;
    if (s == 0) return v;
    uint32_t res = ror32(v, s);
    c->c = res >> 31;
    return res;
}

static inline uint32_t ntr_saturate(Cpu* c, int64_t x) {
    const int64_t max = 0x7FFFFFFF, min = -max - 1;
    if (x > max || x < min) {
        c->q = 1;
        return (uint32_t)(x > max ? max : min);
    }
    return (uint32_t)x;
}
static inline uint32_t qadd(Cpu* c, uint32_t a, uint32_t b) {
    return ntr_saturate(c, (int64_t)(int32_t)a + (int32_t)b);
}
static inline uint32_t qsub(Cpu* c, uint32_t a, uint32_t b) {
    return ntr_saturate(c, (int64_t)(int32_t)a - (int32_t)b);
}

static inline uint32_t clz32(uint32_t v) { return v ? (uint32_t)__builtin_clz(v) : 32; }

// --- system (implemented by the runtime) ----------------------------------------

uint32_t cpsr_read(const Cpu* c) NTR_CXX("_ZN3ntr9cpsr_readERKNS_3CpuE");
void cpsr_write(Cpu* c, uint32_t value, uint32_t field_mask) NTR_CXX("_ZN3ntr10cpsr_writeERNS_3CpuEjj");
uint32_t spsr_read(const Cpu* c) NTR_CXX("_ZN3ntr9spsr_readERKNS_3CpuE");
void spsr_write(Cpu* c, uint32_t value, uint32_t field_mask) NTR_CXX("_ZN3ntr10spsr_writeERNS_3CpuEjj");

void swi(Cpu* c, uint32_t number) NTR_CXX("_ZN3ntr3swiERNS_3CpuEj");
void mcr(Cpu* c, uint32_t cp, uint32_t op1, uint32_t value, uint32_t crn, uint32_t crm, uint32_t op2)
    NTR_CXX("_ZN3ntr3mcrERNS_3CpuEjjjjjj");
uint32_t mrc(Cpu* c, uint32_t cp, uint32_t op1, uint32_t crn, uint32_t crm, uint32_t op2)
    NTR_CXX("_ZN3ntr3mrcERNS_3CpuEjjjjj");

void call_indirect(Cpu* c, uint32_t target) NTR_CXX("_ZN3ntr13call_indirectERNS_3CpuEj");
void poll(Cpu* c) NTR_CXX("_ZN3ntr4pollERNS_3CpuE");
void exception_return(Cpu* c) NTR_CXX("_ZN3ntr16exception_returnERNS_3CpuE");
void blob_interpret(Cpu* c, uint32_t pc, uint32_t stop) NTR_CXX("_ZN3ntr14blob_interpretERNS_3CpuEjj");
#define NTR_BLOB_CODE __attribute__((flatten))
#define NTR_BLOB_IN(c, g) \
    Cpu c##_copy = *g;    \
    Cpu* const c = &c##_copy
#define NTR_BLOB_OUT(c, g) (*g = *c)
#define NTR_BLOB_POLL(c, g)               \
    do {                                  \
        if (NTR_UNLIKELY(--c->budget < 0)) { \
            *g = *c;                      \
            poll(g);                      \
            *c = *g;                      \
        }                                 \
    } while (0)
_Noreturn void unhandled(Cpu* c, uint32_t pc, const char* what) NTR_CXX("_ZN3ntr9unhandledERNS_3CpuEjPKc");

void trace_enter(uint32_t addr) NTR_CXX("_ZN3ntr11trace_enterEj");
#ifdef NTR_TRACE
#define NTR_ENTER(addr) trace_enter(addr)
#else
#define NTR_ENTER(addr) ((void)0)
#endif

extern uint8_t g_mod_hook_flags[] NTR_CXX("_ZN3ntr16g_mod_hook_flagsE");
void mod_hook_dispatch(Cpu* c, uint32_t slot, GuestFn inner)
    NTR_CXX("_ZN3ntr17mod_hook_dispatchERNS_3CpuEjPFvS1_E");
#ifdef NTR_NO_MOD_HOOKS
#define NTR_HOOK_GATE(slot, inner) ((void)0)
#else
#define NTR_HOOK_GATE(slot, inner)                  \
    if (NTR_UNLIKELY(g_mod_hook_flags[slot])) {     \
        mod_hook_dispatch(c, slot, &inner);         \
        return;                                     \
    }
#endif

// --- routine tables (registry.h) --------------------------------------------------

typedef struct FuncEntry {
    uint32_t addr;
    uint32_t thumb;
    GuestFn fn;
    uint32_t slot;
    const char* name;
} FuncEntry;

typedef struct ModuleEntry {
    const char* name;
    uint32_t base;
    uint32_t size;
    const FuncEntry* funcs;
    uint32_t count;
    const uint32_t* code;
    uint32_t code_count;
} ModuleEntry;

extern const ModuleEntry kRecompModules[] NTR_CXX("_ZN3ntr14kRecompModulesE");
extern const uint32_t kRecompModuleCount NTR_CXX("_ZN3ntr18kRecompModuleCountE");
extern const uint32_t kModHookSlots NTR_CXX("_ZN3ntr13kModHookSlotsE");

// Last, because nothing above may use them: the generated code writes its casts the C++ way,
// uint32_t(x). The names keep their meaning as types wherever no parenthesis follows.
#define int8_t(x) ((int8_t)(x))
#define int16_t(x) ((int16_t)(x))
#define int32_t(x) ((int32_t)(x))
#define int64_t(x) ((int64_t)(x))
#define uint8_t(x) ((uint8_t)(x))
#define uint16_t(x) ((uint16_t)(x))
#define uint32_t(x) ((uint32_t)(x))
#define uint64_t(x) ((uint64_t)(x))
