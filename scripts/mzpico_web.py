#!/usr/bin/env python3
"""The card's web interface from a command line (docs/cloud.md, "REST API").

  mzpico_web.py <address> pair <code> [password]   set the password; <code> is what
                                                   Setup's Receive page shows while it waits
  mzpico_web.py <address> login [password]         prints a session token
                                                   (no password given: it is asked for, unseen)
  mzpico_web.py <address> get <path> [token]       e.g. get /api/v1/status <token>
  mzpico_web.py <address> post <path> [token] [body]

The password never goes to the card: only SHA-256(salt || password) when it is
set, and a proof made of that and the card's nonce when logging in.
"""
import getpass, hashlib, http.client, json, os, sys


def call(host, method, path, token="", body=""):
    c = http.client.HTTPConnection(host, timeout=20)
    h = {"X-MZPico": "1"}
    if token: h["X-MZPico-Token"] = token
    c.request(method, path, body=body or None, headers=h)
    r = c.getresponse()
    return r.status, r.read().decode(errors="replace")


def sha(*parts): return hashlib.sha256(b"".join(parts)).digest()


def main(a):
    a = list(a)
    if len(a) < 3: sys.exit(__doc__)
    host, what = a[1], a[2]
    if what == "pair" and len(a) in (4, 5):
        if len(a) == 4: a.append(getpass.getpass("New web password: "))
        salt = os.urandom(8)
        s, t = call(host, "POST", "/api/v1/session:pair", body="code=%s&salt=%s&hash=%s" % (a[3], salt.hex(), sha(salt, a[4].encode()).hex()))
    elif what == "login" and len(a) in (3, 4):
        if len(a) == 3: a.append(getpass.getpass("Web password: "))
        s, t = call(host, "POST", "/api/v1/session:hello")
        h = json.loads(t)
        if not h.get("set"): sys.exit("no password is set: pair first (Setup, Receive, Start shows the code)")
        proof = sha(sha(bytes.fromhex(h["salt"]), a[3].encode()), bytes.fromhex(h["nonce"]))
        s, t = call(host, "POST", "/api/v1/session:login", body="nonce=%s&proof=%s" % (h["nonce"], proof.hex()))
    elif what == "get" and len(a) in (4, 5):
        s, t = call(host, "GET", a[3], a[4] if len(a) > 4 else "")
    elif what == "post" and len(a) in (4, 5, 6):
        s, t = call(host, "POST", a[3], a[4] if len(a) > 4 else "", a[5] if len(a) > 5 else "")
    else:
        sys.exit(__doc__)
    print(s, t.strip())
    ok = s == 200
    if ok and what in ("get", "post"):          # a 200 that says no (a job the card refused) is no success
        try: ok = json.loads(t).get("ok", True) is not False
        except (ValueError, AttributeError): pass
    if what in ("pair", "login") and s == 200:
        j = json.loads(t)
        ok = bool(j.get("ok")) and bool(j.get("token"))
        if ok: print("token:", j["token"])
        else: print("NOT DONE:", j.get("text", "the card refused"))
    sys.exit(0 if ok else 1)


if __name__ == "__main__":
    main(sys.argv)
