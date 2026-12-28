#pragma once
// The signature of a firmware file (issue #63): ECDSA P-256 over the SHA-256
// of the image, made by scripts/fw_sign.py in the release workflow. It lies in
// the image itself (FwMark::sig), so a signed file is still an ordinary .uf2;
// for the hash those 64 bytes count as zeros. The hash covers the mark, so the
// board and the version are signed too.
#include <stdint.h>

namespace fwsig {

enum Result : uint8_t {
    NONE = 0,           // the file has no signature
    GOOD,
    BAD,                // by no key of this firmware, or the file was changed
    NO_KEY,             // this firmware has no key to check it with
    NO_MEMORY,
};

bool have_keys();       // fw_keys.inc is not empty
bool present(const uint8_t sig[64]);

// Takes some 100 000 field operations, so it goes in pieces
class Verify {
public:
    ~Verify() { end(); }
    void begin(const uint8_t digest[32], const uint8_t sig[64]);
    bool step();                    // true = finished, result() is there
    Result result() const { return result_; }
    void end();
private:
    struct Work;
    bool next_key();
    Work* w_ = nullptr;
    Result result_ = NONE;
};

}  // namespace fwsig
