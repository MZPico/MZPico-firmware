#pragma once

// The two core stacks: where they are, how much of them has been used.
//
// RP2040 memory above the 256 KB main RAM (pico-sdk memmap_default.ld):
//   0x20040000-0x20041000  SCRATCH_X  core 1's stack, top at 0x20041000
//   0x20041000-0x20042000  SCRATCH_Y  core 0's stack, top at 0x20042000
// Nothing else is placed in either bank (CMake sets PICO_STACK_SIZE and
// PICO_CORE1_STACK_SIZE to 0x1000, so the link fails if something is), so
// each core has 4 KB. Below core 1's stack is __HeapLimit (0x20040000): an
// overflow there writes into the top of the heap, silently. Below core 0's
// stack is the top of core 1's.
//
// core_stack_paint() fills both with a pattern before core 1 starts; the
// high-water mark is the lowest word that no longer holds it, and the
// lowest CORE_STACK_CANARY_WORDS words are the overflow canary. Both are
// only as good as a pattern can be: a frame whose low part is never
// written (an unused buffer) is not seen, and an overflow that jumps over
// the canary without writing to it is not either.

#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

#define CORE_STACK_CANARY_WORDS 4

// Core 0, in device_main, before core 1 is launched (it paints core 1's
// whole stack and its own below the current frame): ~8 KB of word stores.
void core_stack_paint(void);

// Core 1, once, between the boot phase and listen_loop: notes how deep
// boot went and paints the stack again below the current frame, so that
// the high-water mark from here on is the bus handlers' own (boot alone
// uses ~1.9 KB: iniparser_getstring has a 1 KB frame). ~4 KB of word
// reads and stores.
void core_stack_boot_done(void);

typedef struct {
    uint16_t size;      // bytes
    uint16_t used;      // high-water mark in bytes (== size once the bottom word is hit)
    bool     overflow;  // a canary word at the low end was overwritten
} core_stack_info_t;

// core: 0; 1 = core 1 since core_stack_boot_done(); 3 = core 1's boot
// phase; 2 = the borrowed stack of the boot-time ini parse (below).
// Reads the other core's stack without stopping it: a figure, not a proof.
void core_stack_info(unsigned core, core_stack_info_t *out);

// For CARDINFO: the high-water mark in 16-byte units, rounded up, at most
// 0xFE; 0xFF = the canary is gone (overflow); 0 = not painted.
uint8_t core_stack_used16(unsigned core);

// "{"core0":{...},"core1":{...},"ini":{...},"paint_us":n,...}" for /api/heap.
// Returns the snprintf length.
int core_stack_json(char *buf, size_t len);

// Core 1, at boot only: run fn(arg) on a stack borrowed from the top of
// the heap region - the CORE_STACK_BORROW_SIZE bytes below __HeapLimit,
// which malloc has not reached at boot. For iniparser_load, whose frames
// come to ~8.2 KB (five 1 KB line buffers, a FIL, sscanf; ~8.9 KB when it
// reports a syntax error): twice the whole core stack. Until v0.7.0 that
// call simply ran ~4.7 KB past the low end of the core-1 stack into the
// same memory, with nothing keeping the heap out of it.
//
// For the call's lifetime the heap ENDS at the borrowed stack's low end
// (core_stack.c owns _sbrk): neither fn's own allocations (the ini
// dictionary has no size limit) nor the other core's can reach the frames.
// What does not fit below it fails - malloc returns NULL - instead of
// overwriting them; core_stack_borrow_denied() counts such refusals
// ("denied" in /api/heap). iniparser does not report them: it returns the
// lines it got so far as if that were the file, so the caller has to look
// at the count (device.cpp ini_load_big_stack). Nothing is allocated for the stack and the heap layout is
// untouched; the memory is the heap's again when fn returns. Only if the
// heap already reaches into those 12 KB (it cannot at boot) does fn run on
// the caller's stack, as before, and the canary reports it.
// Core 0: forget everything on its stack and run fn from the stack's top.
// For work that ends in a reboot and comes on top of whatever the core was
// doing - the reset escape hatch's flush, 2 KB deep, in the interrupt: on
// top of a thread 2 KB deep itself (an mDNS packet, a REST request) it ran
// below the stack, into core 1's. Nothing of what was interrupted runs again,
// so its frames are free to use: the flush has the whole 4 KB. fn must not
// return and must not use anything that lived on the old stack. Interrupt
// or thread, both use the main stack pointer here (no RTOS).
void core_stack_core0_from_top(void (*fn)(void)) __attribute__((noreturn));

#define CORE_STACK_BORROW_SIZE 0x3000u
void *core_stack_call_borrowed(void *(*fn)(void *), void *arg);
uint32_t core_stack_borrow_denied(void);

#ifdef __cplusplus
}
#endif
