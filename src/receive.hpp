#pragma once
// Files from a browser onto the card (issue #66, Pico W): the hand-over
// between the web server on core 0 (rest_api.cpp) and the storage on core 1.
//
// Core 1 may write only while the Z80 waits for it, so nothing is taken unless
// Setup's page "Receive" is open and asks again and again: each poll() writes
// one piece. The data goes through a ring; while it is full core 0 does not
// acknowledge more, and the browser waits.
//
// One file at a time. A request has a number; core 1 answers it (`answered`)
// and later says that it is over (`finished`). Every field has one writer.
#include <stdint.h>

namespace rx {

constexpr unsigned NAME_LEN = 59;           // as pick::NAME_LEN: longer ones cannot be picked
constexpr unsigned PATH_LEN = 63;           // ... and pick::PATH_LEN

enum Answer : uint8_t {
    WAIT = 0,           // not yet
    OK,
    EXISTS,             // and `replace` was not given
    IN_USE,             // mounted, open, read-only, or a folder
    FULL,
    BAD_NAME,
    TOO_LONG,
    UNSAVED,            // mzpico.ini, while Setup has unsaved changes to it
    FAILED,             // the storage
    CLOSED,             // the page on the MZ-800 was left
};

// ---- core 1 ----
// folder: "sd:/" or "sd:/games"; keep: a path that must not be replaced, "" =
// none; fixed: nothing in the folder may be. false: why() says it
bool start(const char* folder, const char* keep, bool fixed);
void poll();
// tidy: delete an unfinished file. Never waits for core 0
void stop(bool tidy);
void tidy();                                // gives the ended Receive's buffer back as soon as core 0 let go of it
bool holding();                             // it is still held (tests)
bool running();                             // false after start(): stopped by itself, why()
const char* why();
unsigned received();                        // files since start()
void text(char out[29]);                    // the code and what is going on

// ---- core 0 ----
void core0_poll();                          // from the main loop, not from a callback
bool is_open();
bool code_ok(const char* code);             // counts the wrong ones: too many close the page
bool pair_ok(const char* code);             // the code as the key to the web password: far fewer tries, once a session
void pair_heard(const char* code);          // a pairing request that is not even looked at: its code was on the wire all the same
void pair_done();                           // a password was stored: this session sets no other
// Asks for a file; check: only whether it would be taken. false: the one before
// is not over yet, try again
bool ask(const char* name, uint32_t size, bool replace, bool check);
Answer answer();                            // to the last ask()
uint32_t put(const uint8_t* p, uint32_t n); // bytes taken, 0 = full
Answer result();                            // all of it was put: is it stored?
void give_up();                             // the last ask() will not be finished

}  // namespace rx

// the card's, or a test's (receive_env.cpp)
uint32_t rx_ms(void);
uint32_t rx_random(void);
