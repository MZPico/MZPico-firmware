// src/core_stack.c on an emulated Cortex-M (Thumb-1 code, as on the
// RP2040): the paint, the high-water marks, the canary, the fresh paint
// after boot and the borrowed stack with its register-level stack switch.
// The test runs on the "core 0" stack and steps onto the "core 1" stack
// for the parts that core 1 runs.

#include <stdint.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>

#include "core_stack.h"

extern uint32_t __StackBottom[], __StackTop[], __StackOneBottom[], __StackOneTop[];
extern char __StackLimit[];

// ---- semihosting ----
static int semi(int op, void *arg) {
    register int r0 __asm("r0") = op;
    register void *r1 __asm("r1") = arg;
    __asm volatile("bkpt 0xAB" : "+r"(r0) : "r"(r1) : "memory");
    return r0;
}
static void out(const char *s) { semi(0x04, (void *)s); }
static void quit(int code) {
    uint32_t blk[2] = {0x20026, (uint32_t)code};   // ADP_Stopped_ApplicationExit
    semi(0x20, blk);                               // SYS_EXIT_EXTENDED
    for (;;) {}
}

// ---- stubs ----
static uint32_t g_time, g_untouched = 0x10000, g_untouched_after;
uint32_t time_us_32(void) { return g_time += 3; }
// Asked before the borrowed call (room?) and after it (still clear?)
uint32_t heap_diag_untouched(void) {
    const uint32_t r = g_untouched;
    if (g_untouched_after) { g_untouched = g_untouched_after; g_untouched_after = 0; }
    return r;
}

static int checks, fails;
static char line[200];
#define CHECK(c) do { checks++; if (!(c)) { fails++; snprintf(line, sizeof line, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); out(line); } } while (0)

// Run fn(arg) with sp = top (the same switch as core_stack.c's)
static void *__attribute__((naked, noinline)) on_stack(void *(*fn)(void *), void *arg, void *top) {
    (void)fn; (void)arg; (void)top;
    __asm volatile("push {r4, lr}\n mov r4, sp\n mov sp, r2\n mov r3, r0\n mov r0, r1\n blx r3\n mov sp, r4\n pop {r4, pc}\n");
}

// Uses about n bytes of stack (and really writes them); notes where its buffer was
static volatile uintptr_t g_where;
static void *__attribute__((noinline)) burn(void *n) {
    volatile uint8_t buf[(uintptr_t)n];
    for (uintptr_t i = 0; i < (uintptr_t)n; i++) buf[i] = (uint8_t)(i * 7 + 1);
    g_where = (uintptr_t)&buf[0];
    return (void *)((uintptr_t)n + 1);
}
static void *boot_done_thunk(void *x) { core_stack_boot_done(); return x; }
static void *borrow_thunk(void *n) { return core_stack_call_borrowed(burn, n); }

static bool where_in(void *lo, void *hi) { return g_where >= (uintptr_t)lo && g_where < (uintptr_t)hi; }

int main(void) {
    core_stack_info_t s;
    void *c1top = __StackOneTop;
    void *p;

    // Not painted yet: nothing is reported
    core_stack_info(1, &s); CHECK(s.size == 0 && s.used == 0 && !s.overflow);
    CHECK(core_stack_used16(1) == 0 && core_stack_used16(0) == 0);

    core_stack_paint();
    core_stack_info(1, &s); CHECK(s.size == 4096 && s.used == 0 && !s.overflow);
    core_stack_info(0, &s); CHECK(s.size == 4096 && s.used > 0 && s.used < 1024 && !s.overflow);
    const uint16_t c0_before = s.used;

    // "Core 1" boots 1000 bytes deep
    p = on_stack(burn, (void *)1000, c1top);
    CHECK(p == (void *)1001 && where_in(__StackOneBottom, __StackOneTop));
    core_stack_info(1, &s); CHECK(s.used >= 1000 && s.used < 1100 && !s.overflow);
    const uint16_t boot = s.used;
    CHECK(core_stack_used16(1) == (boot + 15) / 16);

    // ...then serves the bus: boot's depth is kept apart, the mark starts again
    on_stack(boot_done_thunk, 0, c1top);
    core_stack_info(3, &s); CHECK(s.used == boot && s.size == 4096 && !s.overflow);
    core_stack_info(1, &s); CHECK(s.used < 64 && !s.overflow);
    on_stack(burn, (void *)300, c1top);
    core_stack_info(1, &s); CHECK(s.used >= 300 && s.used < 400 && !s.overflow);
    // the mark only grows
    on_stack(burn, (void *)100, c1top);
    core_stack_info(1, &s); CHECK(s.used >= 300 && s.used < 400);

    // Core 0 used some more stack meanwhile (this function's calls)
    core_stack_info(0, &s); CHECK(s.used >= c0_before && !s.overflow);

    // The borrowed stack: 8 KB deep, far more than a core stack holds
    g_untouched = 0x10000;
    p = on_stack(borrow_thunk, (void *)8000, c1top);
    CHECK(p == (void *)8001 && where_in((void *)((uintptr_t)__StackLimit - CORE_STACK_BORROW_SIZE), __StackLimit));
    core_stack_info(2, &s); CHECK(s.size == CORE_STACK_BORROW_SIZE && s.used >= 8000 && s.used < 8200 && !s.overflow);
    core_stack_info(1, &s); CHECK(s.used < 400 && !s.overflow);          // none of it on core 1's own stack
    // The heap grew into it while it was in use: reported
    g_untouched = 0x10000; g_untouched_after = CORE_STACK_BORROW_SIZE - 4;
    on_stack(borrow_thunk, (void *)500, c1top);
    core_stack_info(2, &s); CHECK(s.used >= 500 && s.used < 700 && s.overflow);
    // No untouched heap to borrow: fn runs on the caller's stack
    g_untouched = CORE_STACK_BORROW_SIZE + 0x1000;
    p = on_stack(borrow_thunk, (void *)600, c1top);
    CHECK(p == (void *)601 && where_in(__StackOneBottom, __StackOneTop));
    core_stack_info(1, &s); CHECK(s.used >= 600 && s.used < 800 && !s.overflow);

    // Overflow: the lowest word of core 1's stack is written
    volatile uint32_t *c1 = __StackOneBottom;
    c1[CORE_STACK_CANARY_WORDS] = 0;           // just above the canary: deep, not yet over
    core_stack_info(1, &s); CHECK(s.used == 4096 - 4 * CORE_STACK_CANARY_WORDS && !s.overflow);
    CHECK(core_stack_used16(1) == 0xFE);
    c1[1] = 0;                                 // inside the canary
    core_stack_info(1, &s); CHECK(s.overflow);
    CHECK(core_stack_used16(1) == 0xFF);
    // A boot-time overflow stays reported after the fresh paint
    on_stack(boot_done_thunk, 0, c1top);
    core_stack_info(1, &s); CHECK(s.overflow);
    CHECK(core_stack_used16(1) == 0xFF);
    CHECK(core_stack_used16(0) != 0xFF && core_stack_used16(0) != 0);

    static char json[400];
    const int n = core_stack_json(json, sizeof json);
    CHECK(n > 0 && n < (int)sizeof json && json[0] == '{' && json[n - 1] == '}');
    CHECK(strstr(json, "\"core1\":{\"size\":4096,") && strstr(json, "\"ini\":{\"size\":12288,"));
    out(json); out("\n");

    snprintf(line, sizeof line, "%d checks, %d failures\n", checks, fails);
    out(line);
    quit(fails ? 1 : 0);
}

// ---- start-up ----
extern uint32_t __data_load, __data_start, __data_end, __bss_start__, __bss_end__;
void reset(void) {
    for (uint32_t *s = &__data_load, *d = &__data_start; d < &__data_end;) *d++ = *s++;
    for (uint32_t *d = &__bss_start__; d < &__bss_end__;) *d++ = 0;
    main();
    for (;;) {}
}
static void fault(void) { out("FAULT\n"); quit(2); }
__attribute__((section(".vectors"), used)) static void *const vectors[16] = {
    __StackTop, reset, fault, fault, fault, fault, fault, 0, 0, 0, 0, fault, 0, 0, fault, fault,
};
