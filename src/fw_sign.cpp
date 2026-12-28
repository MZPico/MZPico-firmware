// See fw_sign.hpp
#include "fw_sign.hpp"
#include "mbedtls/ecdsa.h"
#include <new>
#include <string.h>

#ifndef FW_KEYS_FILE                    // a test build may bring its own
#define FW_KEYS_FILE "fw_keys.inc"
#endif

namespace fwsig {

static const char* const KEYS[] = {
#include FW_KEYS_FILE
    nullptr
};
constexpr unsigned KEY_COUNT = sizeof(KEYS) / sizeof(KEYS[0]) - 1;

// Field operations per step(): see tests/fw_update/speed.sh
constexpr unsigned OPS = 1000;

struct Verify::Work {
    mbedtls_ecp_group grp;
    mbedtls_ecp_point q;
    mbedtls_mpi r, s;
    mbedtls_ecdsa_restart_ctx rs;
    uint8_t digest[32];
    unsigned key;
};

bool have_keys() { return KEY_COUNT != 0; }

bool present(const uint8_t sig[64]) {
    uint8_t any = 0;
    for (int i = 0; i < 64; i++) any |= sig[i];
    return any != 0;
}

static uint8_t nibble(char c) { return (uint8_t)(c <= '9' ? c - '0' : (c | 0x20) - 'a' + 10); }

void Verify::end() {
    if (!w_) return;
    mbedtls_ecdsa_restart_free(&w_->rs);
    mbedtls_mpi_free(&w_->s);
    mbedtls_mpi_free(&w_->r);
    mbedtls_ecp_point_free(&w_->q);
    mbedtls_ecp_group_free(&w_->grp);
    delete w_;
    w_ = nullptr;
}

bool Verify::next_key() {
    uint8_t b[65];
    const char* k = KEYS[w_->key];
    if (strlen(k) != sizeof(b) * 2) return false;
    for (unsigned i = 0; i < sizeof(b); i++) b[i] = (uint8_t)(nibble(k[2 * i]) << 4 | nibble(k[2 * i + 1]));
    return !mbedtls_ecp_point_read_binary(&w_->grp, &w_->q, b, sizeof(b));
}

void Verify::begin(const uint8_t digest[32], const uint8_t sig[64]) {
    end();
    if (!present(sig)) { result_ = NONE; return; }
    if (!have_keys()) { result_ = NO_KEY; return; }
    result_ = NO_MEMORY;
    w_ = new (std::nothrow) Work;
    if (!w_) return;
    mbedtls_ecp_group_init(&w_->grp);
    mbedtls_ecp_point_init(&w_->q);
    mbedtls_mpi_init(&w_->r);
    mbedtls_mpi_init(&w_->s);
    mbedtls_ecdsa_restart_init(&w_->rs);
    memcpy(w_->digest, digest, 32);
    w_->key = 0;
    if (mbedtls_ecp_group_load(&w_->grp, MBEDTLS_ECP_DP_SECP256R1) ||
        mbedtls_mpi_read_binary(&w_->r, sig, 32) || mbedtls_mpi_read_binary(&w_->s, sig + 32, 32) || !next_key()) end();
}

bool Verify::step() {
    if (!w_) return true;
    mbedtls_ecp_set_max_ops(OPS);
    const int e = mbedtls_ecdsa_verify_restartable(&w_->grp, w_->digest, 32, &w_->q, &w_->r, &w_->s, &w_->rs);
    if (e == MBEDTLS_ERR_ECP_IN_PROGRESS) return false;
    if (e == MBEDTLS_ERR_MPI_ALLOC_FAILED || e == MBEDTLS_ERR_ECP_ALLOC_FAILED) { end(); return true; }    // NO_MEMORY
    if (e && ++w_->key < KEY_COUNT) {
        mbedtls_ecdsa_restart_free(&w_->rs);
        mbedtls_ecdsa_restart_init(&w_->rs);
        if (next_key()) return false;
        end();
        return true;
    }
    result_ = e ? BAD : GOOD;
    end();
    return true;
}

}  // namespace fwsig
