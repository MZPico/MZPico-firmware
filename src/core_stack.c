// Core stack layout, paint, high-water mark and canary: see core_stack.h.

#include "core_stack.h"

#include <stdio.h>

#include "pico/time.h"
#include "heap_diag.h"

// pico-sdk memmap_default.ld. With PICO_STACK_SIZE = PICO_CORE1_STACK_SIZE
// = 0x1000 these are the bounds of SCRATCH_Y and SCRATCH_X.
extern uint32_t __StackBottom, __StackTop;         // core 0
extern uint32_t __StackOneBottom, __StackOneTop;   // core 1
extern char __StackLimit;                          // == __HeapLimit: end of the heap region

#define PAINT 0x5AC3A53Cu

static bool g_painted;
static uint32_t g_paint_us;

// Core 1's boot phase (ini, device creation, mounts at boot), measured and
// painted over by core_stack_boot_done()
static uint16_t g_boot_used;
static bool g_boot_overflow;
static uint32_t g_boot_done_us;

// The borrowed boot stack (core_stack_call_borrowed): what it measured
static uint16_t g_borrow_size, g_borrow_used;
static bool g_borrow_overflow;
static uint32_t g_borrow_us;   // paint + scan time around the call
static volatile uint32_t g_sbrk_denied;   // allocations refused while it was in use (_sbrk below)

void core_stack_paint(void) {
    const uint32_t t0 = time_us_32();
    // Core 1 is not running yet: all of its stack
    for (uint32_t *p = &__StackOneBottom; p < &__StackOneTop; ++p) *p = PAINT;
    // This core: everything below the current stack pointer. An interrupt
    // taken meanwhile only uses (and leaves behind) words we then repaint.
    uint32_t *end;
    __asm volatile("mov %0, sp" : "=r"(end));
    for (uint32_t *p = &__StackBottom; p < end; ++p) *p = PAINT;
    g_paint_us = time_us_32() - t0;
    __asm volatile("" ::: "memory");
    g_painted = true;
}

static void scan(const uint32_t *bot, const uint32_t *top, core_stack_info_t *out) {
    const uint32_t *p = bot;
    while (p < top && *p == PAINT) ++p;
    out->size = (uint16_t)((uintptr_t)top - (uintptr_t)bot);
    out->used = (uint16_t)((uintptr_t)top - (uintptr_t)p);
    out->overflow = (size_t)(p - bot) < CORE_STACK_CANARY_WORDS;
}

void core_stack_boot_done(void) {
    if (!g_painted) return;
    const uint32_t t0 = time_us_32();
    core_stack_info_t s;
    scan(&__StackOneBottom, &__StackOneTop, &s);
    g_boot_used = s.used;
    g_boot_overflow = s.overflow;
    // Fresh paint below the current frame, so that what the bus handlers
    // use shows on its own. A dead canary stays dead (and reported).
    uint32_t *end;
    __asm volatile("mov %0, sp" : "=r"(end));
    if (end > &__StackOneTop) end = &__StackOneTop;   // not on core 1's stack: all of it
    uint32_t *p = &__StackOneBottom;
    if (s.overflow) p += CORE_STACK_CANARY_WORDS;
    for (; p < end; ++p) *p = PAINT;
    g_boot_done_us = time_us_32() - t0;
}

void core_stack_info(unsigned core, core_stack_info_t *out) {
    out->size = out->used = 0;
    out->overflow = false;
    if (core == 2) {
        out->size = g_borrow_size;
        out->used = g_borrow_used;
        out->overflow = g_borrow_overflow;
        return;
    }
    if (!g_painted) return;
    if (core == 0) {
        scan(&__StackBottom, &__StackTop, out);
    } else if (core == 3) {
        out->size = (uint16_t)((uintptr_t)&__StackOneTop - (uintptr_t)&__StackOneBottom);
        out->used = g_boot_used;
        out->overflow = g_boot_overflow;
    } else {
        scan(&__StackOneBottom, &__StackOneTop, out);
        if (g_boot_overflow) out->overflow = true;
    }
}

uint8_t core_stack_used16(unsigned core) {
    core_stack_info_t s;
    core_stack_info(core, &s);
    if (s.overflow) return 0xFF;
    const uint32_t u = (s.used + 15u) / 16u;
    return (uint8_t)(u > 0xFE ? 0xFE : u);
}

int core_stack_json(char *buf, size_t len) {
    core_stack_info_t c0, c1, b, boot;
    core_stack_info(0, &c0);
    core_stack_info(1, &c1);
    core_stack_info(2, &b);
    core_stack_info(3, &boot);
    return snprintf(buf, len,
        "{\"core0\":{\"size\":%u,\"used\":%u,\"overflow\":%u},"
        "\"core1\":{\"size\":%u,\"used\":%u,\"boot\":%u,\"overflow\":%u},"
        "\"ini\":{\"size\":%u,\"used\":%u,\"overflow\":%u,\"denied\":%lu},"
        "\"paint_us\":%lu,\"ini_paint_us\":%lu,\"boot_done_us\":%lu}",
        c0.size, c0.used, c0.overflow ? 1u : 0u,
        c1.size, c1.used, boot.used, c1.overflow ? 1u : 0u,
        b.size, b.used, b.overflow ? 1u : 0u, (unsigned long)g_sbrk_denied,
        (unsigned long)g_paint_us, (unsigned long)g_borrow_us,
        (unsigned long)g_boot_done_us);
}

// r0 = fn, r1 = arg, r2 = top of the other stack (8-byte aligned).
// Thumb-1: sp moves through r4, which the callee preserves.
static void *__attribute__((naked, noinline)) call_on_stack(void *(*fn)(void *), void *arg, void *top) {
    (void)fn; (void)arg; (void)top;
    __asm volatile(
        "push {r4, lr}\n"
        "mov  r4, sp\n"
        "mov  sp, r2\n"
        "mov  r3, r0\n"
        "mov  r0, r1\n"
        "blx  r3\n"
        "mov  sp, r4\n"
        "pop  {r4, pc}\n");
}

// Core 0 only: sp to the top of its stack, then fn - which must not return
// (if it does, this spins). r0 = fn.
// In RAM like the reset handler that calls it.
void __attribute__((naked, noinline, noreturn, section(".time_critical.core_stack_core0_from_top"))) core_stack_core0_from_top(void (*fn)(void)) {
    (void)fn;
    __asm volatile(
        "ldr  r1, 1f\n"
        "mov  sp, r1\n"
        "blx  r0\n"
        "0: b 0b\n"
        ".align 2\n"
        "1: .word __StackTop\n");
}

// ---- the heap's end, movable ----
//
// _sbrk replaces the pico-sdk's weak one (pico_clib_interface,
// newlib_interface.c; same behaviour, PICO_USE_OPTIMISTIC_SBRK = 0) for one
// reason: the end of the heap is a variable. While a borrowed stack is in
// use it is lowered to that stack's low end, so no allocation - by the
// borrowed call itself (the ini dictionary has no size limit) or by the
// other core (WiFi start-up on a Frugal W) - can reach the frames living
// there. An allocation that would need that memory fails (malloc returns
// NULL) instead of overwriting them; core_stack_borrow_denied() tells the
// caller, because iniparser_load does not: out of memory it returns the
// lines it got so far.
extern char end;   // heap start (linker script)
static char *volatile g_heap_end_limit = &__StackLimit;

void *_sbrk(int incr) {
    static char *heap_end;
    if (heap_end == 0) heap_end = &end;
    char *prev_heap_end = heap_end;
    char *next_heap_end = heap_end + incr;
    char *limit = g_heap_end_limit;
    // (only growth is refused: with the end lowered the break may already
    // lie above it, and sbrk(0) must still answer)
    if (__builtin_expect(incr > 0 && next_heap_end > limit, false)) {
        if (limit != &__StackLimit) g_sbrk_denied++;
        return (char *)-1;
    }
    heap_end = next_heap_end;
    return (void *)prev_heap_end;
}

uint32_t core_stack_borrow_denied(void) { return g_sbrk_denied; }

// (the bounds come from a linker symbol, which the compiler takes for a
// one-byte object)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wstringop-overflow"
#pragma GCC diagnostic ignored "-Warray-bounds"
void *core_stack_call_borrowed(void *(*fn)(void *), void *arg) {
    uint32_t *top = (uint32_t *)(void *)&__StackLimit;
    uint32_t *bot = top - CORE_STACK_BORROW_SIZE / sizeof(uint32_t);

    // The heap ends below the region from here on; only then is the break
    // read (under the heap lock on W builds, so an sbrk of the other core
    // that still saw the old end has finished): whatever it shows now
    // cannot move into the region any more.
    g_heap_end_limit = (char *)bot;
    __asm volatile("" ::: "memory");
    if (heap_diag_untouched() < CORE_STACK_BORROW_SIZE) {
        // The heap already reaches into the last 12 KB (no boot gets here:
        // nothing but the snoop rings is allocated yet): on the caller's
        // stack, as up to v0.7.0. The core-1 canary reports it.
        g_heap_end_limit = &__StackLimit;
        return fn(arg);
    }

    uint32_t t0 = time_us_32();
    for (uint32_t *p = bot; p < top; ++p) *p = PAINT;
    uint32_t us = time_us_32() - t0;

    void *r = call_on_stack(fn, arg, top);

    g_heap_end_limit = &__StackLimit;   // the memory is the heap's again

    t0 = time_us_32();
    core_stack_info_t s;
    scan(bot, top, &s);
    g_borrow_size = s.size;
    g_borrow_used = s.used;
    g_borrow_overflow = s.overflow;
    g_borrow_us = us + (time_us_32() - t0);
    return r;
}
#pragma GCC diagnostic pop
