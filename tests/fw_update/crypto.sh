# Sourced by the tests that check firmware signatures: the mbedtls files of the
# firmware as $CRYPTO.a, and two test keys made for this run. Sets CRYPTO_FLAGS.
CRYPTO=${TMPDIR:-/tmp}/fw_crypto_$$
CROOT=$(cd ../.. && pwd)             # the scripts are in tests/<name>/ and go there first
CLIB=$CROOT/external/pico-sdk/lib/mbedtls
[ -f $CLIB/library/ecdsa.c ] || { echo "the SDK's mbedtls is missing: git submodule update --init --recursive"; exit 1; }
mkdir -p $CRYPTO.d
trap 'rm -rf $CRYPTO.d $CRYPTO.a' EXIT
CRYPTO_FLAGS="-I $CLIB/include -DMBEDTLS_CONFIG_FILE=\"fw_mbedtls.h\" -DFW_KEYS_FILE=\"$CRYPTO.d/keys.inc\""
for f in sha256 ecdsa ecp ecp_curves bignum bignum_core platform_util constant_time asn1parse asn1write; do
    cc -O2 -w $CRYPTO_FLAGS -I $CROOT/src -c $CLIB/library/$f.c -o $CRYPTO.d/$f.o &
done
wait
ar rcs $CRYPTO.a $CRYPTO.d/*.o
# the first is the spare, so that a signature by the second takes both
python3 $CROOT/scripts/fw_sign.py keygen $CRYPTO.d/spare.pem > $CRYPTO.d/keys.inc
python3 $CROOT/scripts/fw_sign.py keygen $CRYPTO.d/test.pem >> $CRYPTO.d/keys.inc
python3 $CROOT/scripts/fw_sign.py keygen $CRYPTO.d/other.pem > $CRYPTO.d/other.inc
