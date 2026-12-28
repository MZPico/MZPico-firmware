// The public keys firmware files are signed with, one per line, as
// `scripts/fw_sign.py keygen` prints them: "04...", (65 bytes in hex, a P-256
// point). A file is accepted with a signature by any of them. Meant for two:
// the one the release workflow signs with, and a spare whose private half is
// kept offline (docs/design/firmware-update.md, "The keys").
//
// None yet: signatures are not checked, and nothing is downloaded.
