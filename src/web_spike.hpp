#pragma once
// DIAGNOSTIC BUILD ONLY (-DWEB_SPIKE=ON), issue #87: when can core 1 work for
// a web request? docs/design/web-interface.md, "Time for jobs".
//
// A test job runs on core 1 in one of three ways, started from a browser:
//
//   GET /api/spike?way=b|c|d&op=spin|list&us=5000&n=20&gap=100
//   GET /api/spike                       the counters
//
//   way b   inside a Unicard status read (the explorer polls; menu and Setup
//           do not yet)
//   way c   inside the next read of ANY port served under EXWAIT: the flat
//           dispatch entries point at a thunk for that one access
//   way d   a stolen slice: core 1 holds the Z80 by EXWAIT on its own
//
//   op spin  nothing but waiting `us` microseconds: how long may the Z80 be
//            held (DRAM refresh stops)?
//   op list  reads the root of sd:/ (up to 64 entries): a real storage read
//
// `n` slices, `gap` ms apart. Nothing of this is in a normal build.
#include <stddef.h>
#include <stdint.h>

namespace spike {

enum Way : uint8_t { W_NONE = 0, W_B = 1, W_C = 2, W_D = 3 };
enum Op : uint8_t { OP_SPIN = 0, OP_LIST = 1 };

// ---- core 0 ----
void request(Way way, Op op, uint32_t us, uint32_t n, uint32_t gap_ms);
void core0_poll();
int json(char* out, size_t len);

// ---- core 1 ----
extern volatile bool armed_b;       // readStatus: run a slice
void run_slice();                   // the job; counts and times itself
// what a stolen slice found waiting when it was over (device.cpp)
void note_pending(int kind);        // 0 nothing, 1 read served, 2 read nobody listens on, 3 write

}  // namespace spike

// device.cpp
void spike_request_stolen(void);
