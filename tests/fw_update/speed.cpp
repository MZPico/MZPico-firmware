// See speed.sh: the signature check on an emulated Cortex-M, timed with SysTick
#include "fw_sign.hpp"
#include "sig.h"
#include <malloc.h>
#include <stdio.h>
#include <string.h>

static int semi(int op, const void* arg) {
    register int r0 __asm("r0") = op;
    register const void* r1 __asm("r1") = arg;
    __asm volatile("bkpt 0xAB" : "+r"(r0) : "r"(r1) : "memory");
    return r0;
}
static void quit(int code) { uint32_t b[2] = { 0x20026, (uint32_t)code }; semi(0x20, b); for (;;) {} }

#define SYST ((volatile uint32_t*)0xE000E010)
static uint32_t last;
static uint32_t took_us() {                     // instructions, at 1.5 cycles and 180 MHz
    const uint32_t now = SYST[2], ticks = (last - now) & 0xFFFFFF;
    last = now;
    return (uint32_t)((uint64_t)ticks * 40 * 3 / 2 / 180);     // 25 MHz ticks of 40 instructions
}

extern "C" int test_main() {
    char line[160];
    uint8_t digest[32];
    for (int i = 0; i < 32; i++) digest[i] = (uint8_t)i;
    SYST[1] = 0xFFFFFF; SYST[2] = 0; SYST[0] = 5;
    int bad = 0;
    for (int damaged = 0; damaged < 2; damaged++) {
        digest[7] ^= (uint8_t)damaged;
        fwsig::Verify v;
        uint32_t most = 0, all = 0, steps = 0;
        size_t heap = 0;
        last = SYST[2];
        v.begin(digest, SIG);
        took_us();
        for (bool end = false; !end; steps++) {
            end = v.step();
            const uint32_t t = took_us();
            if (t > most) most = t;
            all += t;
            const size_t h = mallinfo().uordblks;
            if (h > heap) heap = h;
        }
        const bool ok = v.result() == (damaged ? fwsig::BAD : fwsig::GOOD) && most < 100000;
        bad |= !ok;
        snprintf(line, sizeof line, "fw_sign: %s: %s, about %u ms in %u steps, the longest %u ms; %u bytes of heap\n", damaged ? "a wrong signature, two keys" : "a good signature",
                 ok ? "ok" : "FAILED", (unsigned)(all / 1000), (unsigned)steps, (unsigned)(most / 1000), (unsigned)heap);
        semi(4, line);
    }
    quit(bad);
    return 0;
}

extern "C" {
extern uint32_t __data_load[], __data_start[], __data_end[], __bss_start__[], __bss_end__[], __StackTop[];
extern char end[], __StackLimit[];
void* _sbrk(int n) { static char* b = end; char* o = b; if (b + n > __StackLimit) return (void*)-1; b += n; return o; }
void reset() {
    memcpy(__data_start, __data_load, (size_t)((char*)__data_end - (char*)__data_start));
    memset(__bss_start__, 0, (size_t)((char*)__bss_end__ - (char*)__bss_start__));
    test_main();
}
static void fault() { semi(4, "fw_sign speed: a fault\n"); quit(2); }
__attribute__((section(".vectors"), used)) const void* const vectors[16] = {
    __StackTop, (void*)reset, (void*)fault, (void*)fault, (void*)fault, (void*)fault, (void*)fault };
}
