// The public keys firmware files are signed with, one per line, as
// `scripts/fw_sign.py keygen` prints them: "04...", (65 bytes in hex, a P-256
// point). A file is accepted with a signature by any of them. Meant for two:
// the one the release workflow signs with, and a spare whose private half is
// kept offline (docs/design/firmware-update.md, "The keys").
"04b3c6ed85ff885e7a7aa74abf443cdb019595d810d911a3ff23c9c52ac97eab16b43753ba0943d519f57652d549f91c5ea23f9a98ab0fae9f77df9a26d288b311",
"04fa80fbdaa798511ccfd353736211f99a6321a6edf5000047d998ab5d609ff7b702423580c0a4d77b7c6aea1aca6fa67864a6f4cf8fd5dd4118cb5310b7fe3376",
