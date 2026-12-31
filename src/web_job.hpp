#pragma once
// Jobs for core 1 (docs/design/web-interface.md, "Jobs for core 1"): what a
// web request needs of the storage, the ini or the devices is done by core 1,
// and core 1 works for it only inside the Unicard command IDLE - the MZ-800
// asking "anything to do?" (menu, explorer and Setup send it while they wait
// for a key). The card never holds the Z80 for a job on its own.
//
// One job at a time. Core 0 asks; core 1 answers in slices into one buffer of
// BUF bytes; core 0 sends a slice and says so; core 1 makes the next in its
// next IDLE. One writer per field, numbers instead of locks, and core 1 never
// waits for core 0.
#include <stddef.h>
#include <stdint.h>

namespace wj {

constexpr size_t BUF = 4096;        // one slice of an answer
constexpr size_t ARG = 200;         // a path
constexpr uint32_t POLLING_MS = 1000;   // "the MZ-800 is in one of our programs": an IDLE that young

enum Op : uint8_t {
    OP_NONE = 0,
    OP_LIST = 1,        // arg: a folder of sd:/ or flash:/. Answer: JSON, see web_job.cpp
    OP_SETUP_OPEN = 2,  // Setup's draft becomes the browser's. {"ok":true} or why not
    OP_SETUP_CLOSE = 3, // the browser's draft is dropped
    OP_SETUP_PAGES = 4, // the page list of this board
    OP_WEB_PASSWORD = 5,    // arg: the web password's record (web_auth.hpp), written to the ini. {"ok":true} or why not
    OP_FORM = 6,        // arg: a FORM command of Setup (setup_form.hpp) as text, see wjdev::form. Its answer's bytes as hex
    OP_FIELDS = 7,      // arg: a page of Setup. The FIELD record of every row, as hex, in slices
};

enum Take : uint8_t {
    T_WAIT = 0,         // nothing yet
    T_DATA,             // a slice; more will come
    T_END,              // the last slice (it may be empty)
    T_FAIL,             // the job ended with error()
};

enum Err : uint8_t {
    E_OK = 0,
    E_PATH = 200,       // not a path of sd:/ or flash:/
    E_RESET = 201,      // a Z80 reset ended it
    // below 200: a FatFS result
};

// ---- core 0 (the main loop, never an lwIP callback's caller of take) ----
bool mz_polling();
bool busy();                                // a job is under way (or being given up)
bool ask(Op op, const char* arg);           // false: busy, or the argument is too long
Take take(const uint8_t** data, size_t* len);
void sent();                                // the slice take() gave went out
void drop();                                // nobody wants the answer any more
uint8_t error();
uint32_t jobs_done();                       // for the status and the tests

// ---- core 1 ----
void core1_idle();                          // the IDLE command: the time, and one slice
void core1_reset();                         // a Z80 reset: the job is over
// Any Unicard command: a job core 0 gave up is closed here too (its folder
// would stay locked for as long as the program that followed the menu runs).
// No work for the web: two loads, and a close when there is something to close
void core1_tidy();

}  // namespace wj

// What the jobs need of the Unicard device (mz_devices/unicard_web.cpp; the
// host test of the channel has stand-ins). Core 1.
namespace wjdev {
uint8_t setup_open();                       // 0 ok, 1 Setup is open on the MZ-800, 2 the MZ-800 has a file open
void setup_close();
size_t setup_pages(char* out, size_t size); // JSON array elements
uint8_t web_password(const char* record_text);  // 0 stored, 1 the MZ-800 has a file open, 2 it could not be written
// One FORM command for the browser: arg is "op\x1Fn\x1Fpage\x1Fsection\x1Fkey\x1Fvalue"
// (the numbers in decimal). The whole JSON answer into out; returns its length
size_t form(const char* arg, char* out, size_t size);
// Every row's FIELD record of a page: *row is where to go on (0 at first),
// *end is set with the last piece. Returns the piece's length
size_t fields(const char* page, unsigned* row, char* out, size_t size, bool* end);
}
