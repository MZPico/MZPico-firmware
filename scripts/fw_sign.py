#!/usr/bin/env python3
"""Signs MZPico firmware files (.uf2) for the update over the air (issue #63).

  fw_sign.py keygen KEY.pem      make a private key; prints the line with the
                                 public half for src/fw_keys.inc
  fw_sign.py public KEY.pem      print that line again
  fw_sign.py sign FILE.uf2...    sign in place, with the private key in the
                                 environment variable FW_SIGN_KEY (the text of
                                 the .pem file) or --key KEY.pem; every file is
                                 then checked against src/fw_keys.inc
  fw_sign.py keys                how many public keys src/fw_keys.inc has
  fw_sign.py verify FILE.uf2...  check against src/fw_keys.inc (--keys FILE)

The signature is ECDSA P-256 over the SHA-256 of the whole image and lies in
the image's own record (FwMark::sig, src/fw_mark.hpp), taken as zeros for the
hash. src/fw_sign.cpp is the other side. Needs the openssl program.
"""
import argparse, hashlib, os, re, struct, subprocess, sys, tempfile

MAGIC = b"MZPico firmware\0"
SIG_AT = 56                     # offsetof(FwMark, sig); fw_mark.cpp asserts it
HERE = os.path.dirname(os.path.abspath(__file__))
KEYS = os.path.join(HERE, "..", "src", "fw_keys.inc")
SPKI = bytes.fromhex("3059301306072a8648ce3d020106082a8648ce3d030107034200")   # + the 65-byte point


def openssl(*args, data=None):
    p = subprocess.run(["openssl", *args], input=data, capture_output=True)
    if p.returncode:
        sys.exit("openssl %s: %s" % (args[0], p.stderr.decode().strip()))
    return p.stdout


def public_half(pem):
    der = openssl("pkey", "-in", pem, "-pubout", "-outform", "DER")
    if len(der) != len(SPKI) + 65 or not der.startswith(SPKI):
        sys.exit("%s is no P-256 key" % pem)
    return der[len(SPKI):].hex()


def der_to_raw(d):
    def integer(o):
        assert d[o] == 2
        n = d[o + 1]
        return int.from_bytes(d[o + 2:o + 2 + n], "big"), o + 2 + n
    assert d[0] == 0x30
    r, o = integer(2)
    s, _ = integer(o)
    return r.to_bytes(32, "big") + s.to_bytes(32, "big")


def raw_to_der(raw):
    def integer(b):
        b = b.lstrip(b"\0") or b"\0"
        b = b"\0" + b if b[0] & 0x80 else b
        return bytes([2, len(b)]) + b
    body = integer(raw[:32]) + integer(raw[32:])
    return bytes([0x30, len(body)]) + body


def load(path):
    """The file, where its signature lies in it, the hash of its image."""
    data = bytearray(open(path, "rb").read())
    if not data or len(data) % 512:
        sys.exit("%s: no UF2 file" % path)
    at, h = None, hashlib.sha256()
    for i in range(0, len(data), 512):
        m0, m1, _, addr, size, no, count, _ = struct.unpack_from("<8I", data, i)
        if (m0, m1) != (0x0A324655, 0x9E5D5157) or size != 256 or no != i // 512 or count != len(data) // 512 or addr != 0x10000000 + no * 256:
            sys.exit("%s: not a complete flash image" % path)
        page = bytearray(data[i + 32:i + 288])
        if at is None and page.startswith(MAGIC):
            at = i + 32 + SIG_AT
            page[SIG_AT:SIG_AT + 64] = bytes(64)
        h.update(page)
    if at is None:
        sys.exit("%s: no MZPico firmware (or from before v0.9.0)" % path)
    return data, at, h.digest()


def read_keys(path):
    # the C++ compiler takes any layout, so this has to as well
    strings = re.findall(r'"([^"]*)"', re.sub(r'//.*|/\*[\s\S]*?\*/', "", open(path).read()))
    if not all(re.fullmatch(r"04[0-9a-fA-F]{128}", k) for k in strings):
        sys.exit("%s: not a list of public keys" % path)
    return [k.lower() for k in strings]


def verified(path, keys):
    data, at, digest = load(path)
    sig = bytes(data[at:at + 64])
    if not any(sig):
        return "not signed"
    with tempfile.TemporaryDirectory() as t:
        open(t + "/sig", "wb").write(raw_to_der(sig))
        for k in keys:
            open(t + "/pub", "wb").write(SPKI + bytes.fromhex(k))
            p = subprocess.run(["openssl", "pkeyutl", "-verify", "-pubin", "-keyform", "DER", "-inkey", t + "/pub",
                                "-sigfile", t + "/sig"], input=digest, capture_output=True)
            if p.returncode == 0:
                return ""
    return "signed, but by none of the %d key(s) in the firmware" % len(keys)


def main():
    a = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    a.add_argument("command", choices=["keygen", "public", "keys", "sign", "verify"])
    a.add_argument("files", nargs="*")
    a.add_argument("--key")
    a.add_argument("--keys", default=KEYS)
    a = a.parse_intermixed_args()     # files may follow an option
    if not a.files and a.command != "keys":
        sys.exit("no file given")

    if a.command == "keygen":
        for f in a.files:
            if os.path.exists(f):
                sys.exit("%s exists; a key is never overwritten" % f)
            pem = openssl("genpkey", "-algorithm", "EC", "-pkeyopt", "ec_paramgen_curve:P-256")
            with os.fdopen(os.open(f, os.O_WRONLY | os.O_CREAT | os.O_EXCL, 0o600), "wb") as out:
                out.write(pem)
    if a.command in ("keygen", "public"):
        for f in a.files:
            print('"%s",' % public_half(f))
        return
    keys = read_keys(a.keys)
    if a.command == "keys":
        print(len(keys))
        return
    if a.command == "sign":
        with tempfile.TemporaryDirectory() as t:            # mode 0700
            pem = a.key
            if not pem:
                if not os.environ.get("FW_SIGN_KEY"):
                    sys.exit("no key: set FW_SIGN_KEY or use --key")
                pem = t + "/key"
                with open(pem, "w") as f:
                    f.write(os.environ["FW_SIGN_KEY"].strip() + "\n")
            if public_half(pem) not in keys:
                sys.exit("the firmware does not have the public half of this key (%s)" % a.keys)
            for f in a.files:
                data, at, digest = load(f)
                data[at:at + 64] = der_to_raw(openssl("pkeyutl", "-sign", "-inkey", pem, data=digest))
                with open(f, "r+b") as out:
                    out.write(data)
    bad = 0
    for f in a.files:
        why = verified(f, keys)
        bad |= bool(why)
        print("%s: %s" % (f, why or "signature good"))
    sys.exit(bad)


main()
