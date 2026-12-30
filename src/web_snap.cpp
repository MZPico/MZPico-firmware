// The snapshot: see web_snap.hpp. One writer (core 1), a sequence number
// around every change: odd while it is written, and a reader that saw an odd
// number or two different ones reads again.
#include "web_snap.hpp"

#include <atomic>
#include <string.h>

namespace snap {
namespace {
std::atomic<uint32_t> g_seq{0};
State g_state;          // zeroed: nothing mounted, no draft
State g_last;           // core 1's own copy of what it published

// The copy races with the writer by design; the sequence number is what
// makes the result right (a torn copy is thrown away)
#ifdef __SANITIZE_THREAD__
__attribute__((no_sanitize_thread))
#endif
void copy(State& to, const State& from) {
    // byte by byte: a library memcpy would be checked by the sanitizer
    const volatile uint8_t* s = reinterpret_cast<const volatile uint8_t*>(&from);
    uint8_t* d = reinterpret_cast<uint8_t*>(&to);
    for (size_t i = 0; i < sizeof(State); i++) d[i] = s[i];
}
}  // namespace

void publish(const State& s) {
    if (!memcmp(&s, &g_last, sizeof(State))) return;
    memcpy(&g_last, &s, sizeof(State));
    // one writer: load and store do (fetch_add is a spin lock with the
    // interrupts off on this processor)
    const uint32_t seq = g_seq.load();
    g_seq.store(seq + 1);           // odd: being written
    copy(g_state, s);
    g_seq.store(seq + 2);
}

void read(State& out) {
    for (;;) {
        const uint32_t a = g_seq.load();
        if (a & 1) continue;
        copy(out, g_state);
        if (g_seq.load() == a) return;
    }
}

}  // namespace snap
