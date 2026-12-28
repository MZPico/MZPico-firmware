#pragma once
// mbedtls as the firmware update needs it (fw_sign.cpp): SHA-256 and the check
// of an ECDSA P-256 signature, small rather than fast. Nothing else uses it;
// the network code has no TLS.
#define MBEDTLS_HAVE_ASM
#define MBEDTLS_BIGNUM_C
#define MBEDTLS_ECP_C
#define MBEDTLS_ECDSA_C
#define MBEDTLS_ASN1_PARSE_C            // demanded by ECDSA_C, not linked in
#define MBEDTLS_ASN1_WRITE_C
#define MBEDTLS_ECP_DP_SECP256R1_ENABLED
#define MBEDTLS_ECP_NIST_OPTIM
#define MBEDTLS_ECP_RESTARTABLE         // in pieces: the Z80 stands still meanwhile
#define MBEDTLS_ECP_WINDOW_SIZE 2
#define MBEDTLS_ECP_FIXED_POINT_OPTIM 0
#define MBEDTLS_MPI_MAX_SIZE 32
#define MBEDTLS_SHA256_C
#define MBEDTLS_SHA256_SMALLER
