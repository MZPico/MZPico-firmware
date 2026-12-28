#pragma once
// The firmware update over the air (issue #63), Pico W only: which version is
// the latest, and its file onto the SD card. Started in Setup, never alone.
//
// The server (api.mzpico.com, mz-catalog workers/api-shim/firmware.js) hands
// the file out piece by piece. Core 0 gets a piece into a buffer, core 1
// writes it to the SD card and asks for the next: no stream crosses the cores,
// and a lost piece is asked for again. All calls are core 1's, none waits for
// the network: call step() again while busy().
//
// Nothing that comes from here is trusted. The file goes through
// Session::open(TEMP_PATH, latest(), FILE_PATH), which wants a good signature
// and that version.
#include <stdint.h>

namespace fwup {

class Fetch {
public:
    enum State : uint8_t { IDLE = 0, LOOKING, LOADING };
    // both false: refused, why() says it
    bool look();                    // for the latest version
    bool load();                    // its file; newer() has to be true
    bool step();                    // false: it failed. IDLE afterwards: done
    // given up. Nothing waits for core 0: a request on its way keeps its memory
    // until it ends. tidy: the unfinished file is deleted
    void cancel(bool tidy);
    // frees the memory of a request given up, once core 0 is done with it: the
    // Unicard device calls it at every command
    static void reap();
    static bool held() { return orphan_ != nullptr; }
    void forget() { latest_[0] = 0; }
    bool busy() const { return state_ != IDLE; }
    State state() const { return state_; }
    const char* why() const { return why_; }
    const char* latest() const { return latest_; }     // "" = not asked yet
    bool newer() const;             // ... than this firmware
    uint8_t percent() const;
    static const char TEMP_PATH[];  // where load() leaves the file: no name the picker shows,
    static const char FILE_PATH[];  // which it gets when the session has found it good
private:
    struct Work;
    bool begin(uint32_t buffer);
    bool ask();
    bool fail(const char* why);
    bool looked();
    bool loaded();
    static void done(void* ctx, int result, const char* msg);
    Work* w_ = nullptr;
    static Work* orphan_;           // cancelled, core 0 still writes into it
    State state_ = IDLE;
    uint32_t size_ = 0;
    char latest_[32] = "";
    char why_[29] = "";
};

extern Fetch fetch;

}  // namespace fwup
