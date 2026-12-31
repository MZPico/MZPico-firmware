"""See run.sh: test.py CARD NAME"""
import gzip, hashlib, json, os, socket, subprocess, sys, threading, time, urllib.parse

checks = fails = 0
def check(c, *say):
    global checks, fails
    checks += 1
    if not c:
        fails += 1
        print("FAIL line %d:" % sys._getframe(1).f_lineno, *say)

card = subprocess.Popen([sys.argv[1]], stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True)
while not (l := card.stdout.readline()).startswith("port "): assert l, "the card did not start"
port = int(l.split()[1])
lock = threading.Lock()
def do(*a):
    with lock:
        card.stdin.write("\t".join(map(str, a)) + "\n"); card.stdin.flush()
        return card.stdout.readline().rstrip("\n")

def get(url, timeout=20, **q):
    """(status, body) of GET; again when the card turned the connection away (it has three, all at work)"""
    for _ in range(300):
        c, b = get1(url, timeout, **q)
        if c or b: return c, b
        time.sleep(.01)
    return 0, b""
def get1(url, timeout=20, **q):
    """(status, body) of GET path; the body is read until the card closes"""
    s = socket.create_connection(("127.0.0.1", port), timeout=timeout)
    u = url + ("?" + urllib.parse.urlencode(q, quote_via=urllib.parse.quote) if q else "")
    s.sendall(("GET %s HTTP/1.1\r\nHost: PicoW\r\nX-MZPico: 1\r\n%s\r\n" % (u, TOKEN)).encode())
    b = b""
    try:
        while (x := s.recv(65536)): b += x
    except socket.timeout: b += b"<cut>"
    except ConnectionResetError:            # before any byte: turned away, get() comes again
        if b: b += b"<cut>"
    s.close()
    h, _, t = b.partition(b"\r\n\r\n")
    return int(h.split()[1]) if h.startswith(b"HTTP/") else 0, t
TOKEN = ""                                   # "X-MZPico-Token: ...\r\n" once there is a session
def post(url, body="", token=None, peer=1, method="POST"):
    s = socket.create_connection(("127.0.0.1", port), timeout=20)
    s.sendall(("%s %s HTTP/1.1\r\nHost: PicoW\r\nX-MZPico: 1\r\nX-Test-Peer: %d\r\n%sContent-Length: %d\r\n\r\n%s" % (method, url, peer, TOKEN if token is None else token, len(body), body)).encode())
    b = b""
    try:
        while (x := s.recv(65536)): b += x
    except (ConnectionResetError, socket.timeout): b += b"<cut>"
    s.close()
    h, _, t = b.partition(b"\r\n\r\n")
    try: return int(h.split()[1]), json.loads(t)
    except ValueError: return 0, t
def listing(path, **kw):
    c, b = get("/api/v1/files", path=path, **kw)
    try: return c, json.loads(b)
    except ValueError: return c, b
def status(): return json.loads(get("/api/v1/status")[1])
def ours():
    """the card has seen the polls again (the card's main thread also runs the test's commands: a long one stops them)"""
    for _ in range(400):
        if status()["mz"] == "ours": return
        time.sleep(.01)

# ---- who may: nothing of the web interface without a session, no session without a password,
# ---- no password without the code the MZ-800 shows ----
def H(*parts): return hashlib.sha256(b"".join(parts)).digest()
def hello(peer=1): return post("/api/v1/session:hello", token="", peer=peer)[1]
def proof_of(h, password): return H(H(bytes.fromhex(h["salt"]), password.encode()), bytes.fromhex(h["nonce"])).hex()
def login_with(h, password, peer=1):
    return post("/api/v1/session:login", "nonce=%s&proof=%s" % (h["nonce"], proof_of(h, password)), token="", peer=peer)
def login(password, peer=1): return login_with(hello(peer), password, peer)
def pair(code, password, salt=b"saltsalt", peer=1):
    return post("/api/v1/session:pair", "code=%s&salt=%s&hash=%s" % (code, salt.hex(), H(salt, password.encode()).hex()), token="", peer=peer)
def with_token(t): return "X-MZPico-Token: %s\r\n" % t

c, j = get("/api/v1/status")
check(c == 401 and json.loads(j)["error"] == "pair", c, j)
check(hello()["set"] is False and len(hello()["nonce"]) == 32)
check(hello()["nonce"] != hello()["nonce"], "every hello has its own nonce")
c, j = login("anything")
check(c == 403, "no password is set: nothing logs in", c, j)
time.sleep(1.1)
c, j = pair("4567", "secret")
check(c == 403 and j["error"] == "code", "Receive does not wait: no code is right", c, j)
# old calls: reading is open, changing needs a session
check(get("/api/status")[0] == 200 and get("/api/ping")[0] == 200)
check(post("/api/ramdisk/clear", token="")[0] == 401 and post("/api/command", "cmd=x", token="")[0] == 401)
# the MZ-800 starts Receive: its code is the key
check(do("start", "sd:/", "-", 0) == "ok")
time.sleep(.1)
c, j = pair("0000", "secret")
check(c == 403 and j["error"] == "code", c, j)
do("wstore", 2)
c, j = pair("4567", "secret")
check(c == 200 and j["ok"] is False and j["error"] == "storage" and hello()["set"] is False, "the ini could not be written: no password", c, j)
do("wstore", 0)
c, j = pair("4567", "secret")
check(c == 403, "the code was on the wire and set nothing: not a second time", c, j)
do("stop", "tidy"); time.sleep(.1)
check(do("start", "sd:/", "-", 0) == "ok"); time.sleep(.1)
c, j = pair("4567", "secret")
check(c == 200 and j["ok"] is True and len(j["token"]) == 32, c, j)
first = j["token"]
check(hello()["set"] is True and hello()["salt"] == b"saltsalt".hex())
check(len(do("wstored")) == 54, "the record went to the ini's job", do("wstored"))
do("stop", "tidy"); time.sleep(.1)
check(post("/api/v1/session:pair", "code=4567&salt=%s&hash=%s" % ((b"x" * 8).hex(), "00" * 32), token="")[0] == 403, "Receive was left: the code is dead")
TOKEN = with_token(first)
check(get("/api/v1/status")[0] == 200, "the browser that set the password is logged in")
# logging in
c, j = login("wrong")
check(c == 403 and j["error"] == "password", c, j)
c, j = login("secret")
check(c == 429, "a second try within a second of a failed one waits", c, j)
time.sleep(1.1)
c, j = login("secret")
check(c == 200 and j["ok"] and j["token"] != first, c, j)
second = j["token"]
h = hello()
check(login_with(h, "secret")[0] == 200)
check(login_with(h, "secret")[0] == 403, "a nonce is good once")
time.sleep(1.1)
# two sessions: the third login ended the one idle longest (the first)
TOKEN = with_token(first); check(get("/api/v1/status")[0] == 401, "the oldest session gave way")
TOKEN = with_token(second); check(get("/api/v1/status")[0] == 200)
TOKEN = with_token("0" * 32); check(get("/api/v1/status")[0] == 401, "a made-up token")
TOKEN = ""; c, j = get("/api/v1/status"); check(c == 401 and json.loads(j)["error"] == "login", c, j)
check(post("/api/ramdisk/clear", token="")[0] == 401 and post("/api/ramdisk/clear", token=with_token(second))[0] == 200, "an old call that changes something")
# logout, and ten minutes without a call
check(post("/api/v1/session:logout", token=with_token(second))[0] == 200)
TOKEN = with_token(second); check(get("/api/v1/status")[0] == 401, "logged out")
TOKEN = ""
c, j = login("secret"); check(c == 200, c, j); third = j["token"]
do("skip", 9 * 60 * 1000); TOKEN = with_token(third); check(get("/api/v1/status")[0] == 200, "nine minutes idle: alive (and counted from now again)")
do("skip", 9 * 60 * 1000); check(get("/api/v1/status")[0] == 200)
do("skip", 11 * 60 * 1000); check(get("/api/v1/status")[0] == 401, "eleven minutes idle: over")
TOKEN = ""
# set anew at the MZ-800: every session ends, the new password counts
c, j = login("secret"); check(c == 200); fourth = j["token"]
check(do("start", "sd:/", "-", 0) == "ok"); time.sleep(.1)
c, j = pair("4567", "another", b"SALT2222")
check(c == 200 and j["ok"], c, j); TOKEN = with_token(fourth)
check(get("/api/v1/status")[0] == 401, "a new password ends the sessions of the old one")
do("stop", "tidy")
TOKEN = ""
c, j = login("secret"); check(c == 403, "the old password is gone")
time.sleep(1.1)
c, j = login("another"); check(c == 200 and j["ok"], c, j)
TOKEN = with_token(j["token"])

# ======== attacks (an independent review found the first one in the first version of this code) ========
# -- somebody without the code sends pairing requests while the owner pairs: what the card checks
# -- afterwards must be the owner's record, whatever else arrived meanwhile
check(do("start", "sd:/", "-", 0) == "ok"); time.sleep(.1)
do("wdelay", 400000)                         # the owner's store takes 0.4 s
res = []
th = threading.Thread(target=lambda: res.append(pair("4567", "owners", b"OWNERSLT")))
th.start(); time.sleep(.15)
evil = b"EVILSALT"
r1 = post("/api/v1/session:pair", "code=x&salt=%s&hash=%s" % (evil.hex(), H(evil, b"evil").hex()[:63]), token="", peer=9)    # 63 digits: refused as malformed
r2 = post("/api/v1/session:pair", "code=0000&salt=%s&hash=%s" % (evil.hex(), H(evil, b"evil").hex()), token="", peer=9)      # well formed, no code
r3 = post("/api/v1/session:pair", "code=4567&salt=%s&hash=%s" % (evil.hex(), H(evil, b"evil").hex()), token="", peer=9)      # even the right code: the card is busy
th.join(); do("wdelay", 0)
check(res[0][0] == 200 and res[0][1]["ok"], "the owner paired", res)
check(r1[0] == 400 and r2[0] in (403, 503) and r3[0] == 503, r1[0], r2[0], r3[0])
check(hello()["salt"] == b"OWNERSLT".hex(), "the record is the owner's", hello())
c, j = login("evil", peer=9); check(c == 403, "the attacker's password does not log in", c, j)
c, j = login("owners"); check(c == 200 and j["ok"], "the owner's does", c, j)
do("stop", "tidy"); time.sleep(.1)
# -- three wrong codes and this Receive session sets no password any more, also with the right one
check(do("start", "sd:/", "-", 0) == "ok"); time.sleep(.1)
for k in range(3): check(pair("%04d" % k, "x", peer=9)[0] == 403)
c, j = pair("4567", "tooLate", peer=9); check(c == 403, "after three wrong codes the right one is refused too", c, j)
check(do("text").startswith("on "), "Receive itself still waits", do("text"))
check(hello()["salt"] == b"OWNERSLT".hex(), "and the password is what it was")
do("stop", "tidy"); time.sleep(.1)
# -- the browser that pairs goes away before the answer: the card still takes what it stored
check(do("start", "sd:/", "-", 0) == "ok"); time.sleep(.1)
do("wdelay", 300000)
s7 = socket.create_connection(("127.0.0.1", port))
b7 = "code=4567&salt=%s&hash=%s" % (b"GONESALT".hex(), H(b"GONESALT", b"gone").hex())
s7.sendall(("POST /api/v1/session:pair HTTP/1.1\r\nHost: PicoW\r\nX-MZPico: 1\r\nContent-Length: %d\r\n\r\n%s" % (len(b7), b7)).encode())
time.sleep(.1); s7.close()
time.sleep(1.8); do("wdelay", 0)
check(hello()["salt"] == b"GONESALT".hex(), "stored without an answer: the card checks what the ini holds", hello())
c, j = login("owners"); check(c == 403, "not the password before")
time.sleep(1.1)
c, j = login("gone"); check(c == 200 and j["ok"], c, j); keep = j["token"]
# -- the code that set a password has been on the wire: in this session it sets no second one
c, j = pair("4567", "heard", b"HEARDSLT", peer=9); check(c == 403, "one password a Receive session", c, j)
check(hello()["salt"] == b"GONESALT".hex())
do("stop", "tidy"); time.sleep(.1)
check(do("start", "sd:/", "-", 0) == "ok"); time.sleep(.1)
# -- a store that fails leaves the password and the sessions as they were
do("wstore", 2)
c, j = pair("4567", "never", b"NEVERSLT"); check(c == 200 and j["ok"] is False, c, j)
do("wstore", 0)
check(hello()["salt"] == b"GONESALT".hex() and get("/api/v1/status")[0] == 401)
TOKEN = with_token(keep); check(get("/api/v1/status")[0] == 200, "the session of the old password lives on"); TOKEN = ""
do("stop", "tidy"); time.sleep(.1)
# -- somebody else's wrong logins and hellos do not keep the owner out
stop_evil = False
def hammer():
    while not stop_evil:
        post("/api/v1/session:login", "nonce=%s&proof=%s" % ("00" * 16, "00" * 32), token="", peer=9)
        hello(9)
th = threading.Thread(target=hammer); th.start(); time.sleep(.3)
oks = 0
for k in range(5):
    c, j = login("gone")
    oks += c == 200
stop_evil = True; th.join()
check(oks == 5, "the owner logs in at once, five times, under another address's wrong tries", oks)
h1 = hello()
for k in range(6): hello(9)
check(login_with(h1, "gone")[0] == 200, "another address's hellos do not take the owner's nonce")
check(login_with(hello(9), "wrong", 9)[0] in (403, 429))
check(login("gone", peer=9)[0] == 429, "the address that failed waits itself")
time.sleep(1.1)
c, j = login("gone"); check(c == 200); TOKEN = with_token(j["token"])
# ======== what a second review found ========
# -- a nonce and a session are good from the address they were given to
check(login_with(hello(1), "gone", peer=7)[0] == 403, "another address's nonce")
check(get("/api/v1/status")[0] == 200 and post("/api/v1/setup:close", token=TOKEN, peer=7)[0] == 401, "a token from another address")
# -- hellos from many addresses do not take the owner's nonce (the card keeps none)
h1 = hello()
for k in range(40): hello(20 + k % 8)
check(login_with(h1, "gone")[0] == 200, "forty hellos from eight addresses later")
# -- a wrong proof does not leave the nonce usable... by the count: wrong logins from many addresses
# -- together are held to five at once, then one every two seconds
time.sleep(10.5)                             # the allowance is full again
got = [login_with(hello(30 + k), "guess", peer=30 + k)[0] for k in range(40)]
check(got.count(403) <= 6 and got.count(429) >= 34, "forty addresses, one guess each: a handful are even looked at", got.count(403), got.count(429))
c, j = login("gone"); check(c == 200, "who logged in before is not held up by them", c, j)
check(login("gone", peer=50)[0] == 429, "a stranger is, with the right password too - until the guessing stops")
time.sleep(2.2)
check(login("gone", peer=50)[0] == 200)
# -- twelve hours and a session is over, however busy
c, j = login("gone"); TOKEN = with_token(j["token"])
for k in range(79): do("skip", 9 * 60 * 1000); get("/api/v1/status")
check(get("/api/v1/status")[0] == 200, "twelve hours less a little: alive")
do("skip", 9 * 60 * 1000)
check(get("/api/v1/status")[0] == 401, "over twelve hours: log in again")
c, j = login("gone"); check(c == 200); TOKEN = with_token(j["token"])
# -- the code counts its wrong tries on both ways in: wrong codes with a file use up the tries for the password
check(do("start", "sd:/", "-", 0) == "ok"); time.sleep(.1)
for k in range(2): check(post("/api/receive?x=1", "x" * 16, token="X-Code: %04d\r\n" % k, peer=9, method="PUT")[0] == 403)
check(pair("0002", "x", peer=9)[0] == 403)
c, j = pair("4567", "twelfth", b"TWELFTHS", peer=9); check(c == 403, "the fourth guess is refused whichever way the first three came", c, j)
do("stop", "tidy"); time.sleep(.1)
# -- the code came with a file (in the clear): it sets no password after that
check(do("start", "sd:/", "-", 0) == "ok"); time.sleep(.1)
c, j = post("/api/receive?x=1", "x" * 16, token="X-Code: 4567\r\n", method="PUT")
check(c != 403, "the request passed the code (and has no name: no file)", c, j)
c, j = pair("4567", "heard", b"HEARDSLT", peer=9); check(c == 403, "who heard the code with a file cannot set the password", c, j)
do("stop", "tidy"); time.sleep(.2)
check(hello()["salt"] == b"GONESALT".hex(), "the password is what it was")

# ======== Setup's forms (1a): one FORM command per call, in a job ========
do("idle", 1)
c, j = post("/api/v1/setup:form", "op=3&n=1&page=%3Dpsg&sec=psg&key=enabled&val=")
check(c == 200 and j["ok"] and do("lastform") == "3|1|=psg|psg|enabled|", "the six values reach the card in their order", c, j, do("lastform"))
c, j = post("/api/v1/setup:form", "op=3&n=0&page=Menu&key=name&val=a%20%26%20b%3D1%2B1")
check(c == 200 and do("lastform") == "3|0|Menu||name|a & b=1+1", "a value with every kind of character; a value left out is empty", do("lastform"))
c, j = post("/api/v1/setup:form", "op=1&page=x&val=" + "v" * 80)
check(c == 400 and j["error"] == "param", "a value too long is refused, not cut", c, j)
c, j = post("/api/v1/setup:form", "op=3&n=0&page=Menu&key=name&val=abc%00def")
check(c == 400 and j["error"] == "param" and do("lastform") == "3|0|Menu||name|a & b=1+1", "a NUL in a value is refused, not taken for the end", c, j, do("lastform"))
c, j = post("/api/v1/setup:form", "op=3&page=x&key=a%0Ab")
check(c == 400 and j["error"] == "param", "a line feed in a value", c, j)
c, j = post("/api/v1/setup:form", "op=3&page=" + "p" * 60 + "&sec=" + "s" * 60 + "&key=" + "k" * 60 + "&val=" + "v" * 60)
check(c == 400 and j["error"] == "param", "values too long together", c, j)
c, j = post("/api/v1/setup:form", "op=1&page=nosuch")
check(c == 200 and j["ok"] is False and j["error"] == "card" and j["code"] == 5, "the card's own refusal comes through", c, j)
check(status()["setup"] == "web", "the changes above made Setup the browser's (the card does that itself)")
c, j = post("/api/v1/setup:form", "op=6")
check(c == 200 and j["ok"] and status()["setup"] == "none", "discarded: nobody's", c, j)
c, j = post("/api/v1/setup:fields", "page=Drives")
check(c == 200 and j["ok"] and j["rows"] == 5 and len(j["fields"]) == 5 * 2 * 194 and len(j["head"]) == 6 * 66, "every row's record, from several slices, as one answer", c, str(j)[:80])
check(post("/api/v1/setup:fields", "")[0] == 400 and post("/api/v1/setup:fields", "page=nosuch")[1]["error"] == "card")
keep_t = TOKEN; TOKEN = ""
check(post("/api/v1/setup:form", "op=1&page=x")[0] == 401 and post("/api/v1/setup:fields", "page=x")[0] == 401, "both need the session"); TOKEN = keep_t
do("idle", 0); time.sleep(1.2)
c, j = post("/api/v1/setup:form", "op=1&page=x")
check(c == 503 and j["error"] == "busy", "a program runs: not now", c, j)

# ======== the page and what it shows (0e) ========
sk = socket.create_connection(("127.0.0.1", port), timeout=20)
sk.sendall(b"GET / HTTP/1.1\r\nHost: PicoW\r\n\r\n")
raw = b""
while (x := sk.recv(65536)): raw += x
sk.close()
hd, _, body = raw.partition(b"\r\n\r\n")
check(hd.startswith(b"HTTP/1.1 200") and b"Content-Encoding: gzip" in hd and b"text/html" in hd, hd)
page = gzip.decompress(body).decode()
check(len(body) < 30 * 1024 and page.startswith("<!doctype html>") and page.rstrip().endswith("</script>") and "function sha256" in page, len(body))
check("\n " not in page and "\n//" not in page, "minified: no indentation, no comment lines")
check(get("/send")[0] == 200 and b"send files" in get("/send")[1], "the page that only sends files")
keep_t = TOKEN; TOKEN = ""
check(get("/api/v1/status")[0] == 401, "the status needs the session"); TOKEN = keep_t
st = status()
check(st["version"] == "v-test" and st["board"] in ("Deluxe", "Frugal") and st["flash"] == "2M" and st["uptime"] >= 0, st)
check(st["wifi"] == {"ssid": "home ?net? \u0161???", "ip": "127.0.0.1", "name": "mzpico.local", "rssi": -61}, "a quote or bytes that are no UTF-8 in the network's name cannot break the answer", st["wifi"])
check(st["heap"] == 123456 and st["stack0"] == {"used": 1000, "size": 4096, "overflow": False} and st["stack1"]["used"] == 1001, st)
time.sleep(1.2)                              # the polls of Receive are over: "a program runs"

# ---- nobody polls: the MZ-800 runs a program ----
st = status()
check(st["mz"] == "program" and st["job"] is False, st)
c, j = listing("sd:/")
check(c == 503 and j["error"] == "busy", c, j)

# ---- the MZ-800 in the menu ----
do("idle", 1)
time.sleep(.05)
check(status()["mz"] == "ours")
jobs0 = status()["jobs_done"]
c, j = listing("sd:/")
check(c == 200 and j == {"path": "sd:/", "entries": []}, c, j)

do("mkdir", "sd:/games")
do("touch", "sd:/games/g%03d.mzf", 7)
do("touch", "sd:/it's a file.txt", 1)
c, j = listing("sd:/")
names = {e["n"]: e for e in j["entries"]} if c == 200 else {}
check(set(names) == {"games", "it's a file.txt"} and names["games"]["d"] == 1 and names["it's a file.txt"]["d"] == 0, c, j)
c, j = listing("sd:/games")
check(c == 200 and [e["n"] for e in j["entries"]] == ["g%03d.mzf" % i for i in range(7)] and [e["s"] for e in j["entries"]] == list(range(7)), c, j)
check(status()["jobs_done"] == jobs0 + 3)

# ---- wrong paths ----
c, j = listing("cloud:/")
check(c == 400 and j["error"] == "path", c, j)
c, j = listing("sd:/nothing")
check(c == 404 and j["error"] == "storage", c, j)
c, j = get("/api/v1/files")
check(c == 400, c, j)
c, j = listing("sd:/" + "x" * 300)
check(c in (400, 414), c, j)

# ---- many entries with long names: several slices, each waits for the one before to go out ----
do("mkdir", "sd:/big")
long = "a-long-name-with-many-characters-to-fill-the-slices-quickly-%04d-" + "x" * 150 + ".mzf"
check(do("touch", "sd:/big/" + long, 400) == "ok")
ours()
c, j = listing("sd:/big")
check(c == 200 and len(j["entries"]) == 400 and sorted(e["n"] for e in j["entries"]) == sorted(long % i for i in range(400)), c, str(j)[:200])
# the same with slow polls, and the answer is the same
do("idle", 1, 3000)
ours()
c, k = listing("sd:/big")
check(c == 200 and k == j, c, str(k)[-80:])
do("idle", 1)
ours()

# ---- two at once: one is served, the other told to come again; nothing mixes ----
res = []
def one(): res.append(listing("sd:/big"))
ts = [threading.Thread(target=one) for _ in range(4)]
for t in ts: t.start()
for t in ts: t.join()
ok = [r for r in res if r[0] == 200]
again = [r for r in res if r[0] == 503]
check(len(ok) >= 1 and len(ok) + len(again) == 4 and all(r[1] == j for r in ok) and all(r[1]["error"] == "again" for r in again), [r[0] for r in res])

# ---- the browser goes away in the middle: the job is given up, the next one works ----
do("idle", 1, 20000)                         # slow polls: the answer takes a while
s = socket.create_connection(("127.0.0.1", port)); s.sendall(("GET /api/v1/files?path=sd:/big HTTP/1.1\r\nHost: PicoW\r\nX-MZPico: 1\r\n%s\r\n" % TOKEN).encode())
time.sleep(.1); s.close()
do("idle", 1)
for _ in range(200):
    c, k = listing("sd:/games")
    if c == 200: break
    time.sleep(.02)
check(c == 200 and len(k["entries"]) == 7, c, k)

# ---- the MZ-800 starts a program in the middle: cut after 3 s, then "busy" at once ----
do("idle", 1, 20000)
t0 = time.time()
r = []
th = threading.Thread(target=lambda: r.append(get("/api/v1/files", path="sd:/big")))
th.start(); time.sleep(.15); do("idle", 0); th.join()
check(2.5 < time.time() - t0 < 8 and (r[0][0] == 503 or b"]}" not in r[0][1]), time.time() - t0, r[0][0])
c, k = listing("sd:/games")
check(c == 503 and k["error"] == "busy", c, k)
# back in the menu: the given-up job is cleared by the first poll
do("idle", 1)
for _ in range(200):
    c, k = listing("sd:/games")
    if c == 200: break
    time.sleep(.02)
check(c == 200 and len(k["entries"]) == 7, c, k)

# ---- a Z80 reset in the middle ----
do("idle", 1, 20000)
r = []
th = threading.Thread(target=lambda: r.append(get("/api/v1/files", path="sd:/big")))
th.start(); time.sleep(.15); do("reset"); do("idle", 1); th.join()
# cut short after the head (no end), or refused whole with "reset"
if r[0][0] == 200: check(b'"entries":[' in r[0][1] and not r[0][1].rstrip().endswith(b"]}"), r[0][1][-60:])
else: check(r[0][0] == 500 and json.loads(r[0][1])["error"] == "reset", r[0][0], r[0][1][-60:])
c, k = listing("sd:/games")
check(c == 200 and len(k["entries"]) == 7, c, k)

# ---- a reset before core 1 began the job: it is over with the session, the next one works ----
do("idle", 1); ours()
do("idle", 0)                                # no more polls: for a second the card still counts as polling
r = []
th = threading.Thread(target=lambda: r.append(get("/api/v1/files", path="sd:/games")))
th.start(); time.sleep(.2)                   # asked for, and nobody to begin it
check(status()["job"] is True, "the request is not waiting")
do("reset"); th.join()
check(r[0][0] == 500 and json.loads(r[0][1])["error"] == "reset", r[0][0], r[0][1][-60:])
do("idle", 1)
ours()
c, k = listing("sd:/games")
check(c == 200 and len(k["entries"]) == 7, c, k)

# ---- a request line too long to be read whole is refused, not cut ----
c, k = listing("sd:/" + "%23" * 90)
check(c in (400, 414), c, k)

# ---- more bytes on a connection whose answer is going out are thrown away ----
do("idle", 1, 3000)
s2 = socket.create_connection(("127.0.0.1", port), timeout=20)
s2.sendall(("GET /api/v1/files?path=sd:/big HTTP/1.1\r\nHost: PicoW\r\nX-MZPico: 1\r\n%s\r\n" % TOKEN).encode())
time.sleep(.05); s2.sendall(b"x" * 3000)
b2 = b""
try:
    while (x := s2.recv(65536)): b2 += x
except (ConnectionResetError, socket.timeout): b2 += b"<cut>"
s2.close()
h2, _, t2 = b2.partition(b"\r\n\r\n")
check(h2.startswith(b"HTTP/1.1 200") and b"413" not in b2 and len(json.loads(t2)["entries"]) == 400, h2[:20], t2[-60:])
do("idle", 1)

# ---- the snapshot ----
do("mounts", "1:sd:/disks/cpm.dsk\r2:\rQ:sd:/qd\r")
time.sleep(.05)
check(status()["mounts"] == "1:sd:/disks/cpm.dsk|2:|Q:sd:/qd|", status())
do("idle", 0)
time.sleep(1.2)
st = status()
check(st["mz"] == "program" and st["mounts"] == "1:sd:/disks/cpm.dsk|2:|Q:sd:/qd|", st)

# ---- Setup's draft has one owner ----
do("idle", 1); ours()
check(status()["setup"] == "none")
c, j = get("/api/v1/setup/pages"); j = json.loads(j)
check(c == 200 and [p["n"] for p in j["pages"]] == ["Card", "ini", "Exit"], c, j)
check(post("/api/v1/setup:open") == (200, {"ok": True}))
time.sleep(.05)
check(status()["setup"] == "web" and status()["draft"] == 1, status())
check(post("/api/v1/setup:open") == (200, {"ok": True}), "opening again is the same draft")
check(post("/api/v1/setup:close") == (200, {"ok": True}))
time.sleep(.05)
check(status()["setup"] == "none")
# the MZ-800 has it: the browser is told
do("owner", 1); time.sleep(.05)
check(status()["setup"] == "mz")
c, j = post("/api/v1/setup:open")
check(c == 200 and j["ok"] is False and j["error"] == "mz", c, j)
check(post("/api/v1/setup:close") == (200, {"ok": True}) and status()["setup"] == "mz", "closing does not take the MZ-800's draft")
do("owner", 0)
# the MZ-800 holds a file
do("zfile", 1)
c, j = post("/api/v1/setup:open")
check(c == 200 and j["ok"] is False and j["error"] == "file", c, j)
do("zfile", 0)
# while a program runs: not now
do("idle", 0); time.sleep(1.2)
c, j = post("/api/v1/setup:open")
check(c == 503 and j["error"] == "busy", c, j)
do("idle", 1); ours()
# a forgotten tab: ten minutes without a changing call and the draft is dropped - when the MZ-800 polls
check(post("/api/v1/setup:open") == (200, {"ok": True}))
do("skip", 9 * 60 * 1000); time.sleep(1.5)
check(status()["setup"] == "web", "nine minutes: still the browser's")
do("idle", 0); do("skip", 2 * 60 * 1000); time.sleep(1.5)
check(status()["setup"] == "web", "over the time, but a program runs: it waits")
do("idle", 1)
for _ in range(300):
    if status()["setup"] == "none": break
    time.sleep(.02)
check(status()["setup"] == "none", "eleven minutes and a poll: dropped")
c, k = listing("sd:/games")
for _ in range(200):
    if c == 200: break
    time.sleep(.02); c, k = listing("sd:/games")
check(c == 200 and len(k["entries"]) == 7, "the server's own job leaves the channel free")

# ---- a long body from the flash: every byte, also for three browsers at once ----
def blob(n): return get("/api/v1/blob", n=n)
ref = bytes((i * 31 + (i >> 8) * 7 + (i >> 16)) & 255 for i in range(400000))
for n in (0, 1, 2919, 2920, 2921, 11680, 30000, 400000):
    c, b = blob(n)
    check(c == 200 and b == ref[:n], n, c, len(b))
res = []
ts = [threading.Thread(target=lambda: res.append(blob(200000))) for _ in range(3)]
for t in ts: t.start()
for t in ts: t.join()
check(len(res) == 3 and all(c == 200 and b == ref[:200000] for c, b in res), [(c, len(b)) for c, b in res])
# a reader that goes away in the middle leaves nothing behind
s3 = socket.create_connection(("127.0.0.1", port)); s3.sendall(("GET /api/v1/blob?n=400000 HTTP/1.1\r\nHost: PicoW\r\nX-MZPico: 1\r\n%s\r\n" % TOKEN).encode()); s3.recv(1000); s3.close()
c, b = blob(30000)
check(c == 200 and b == ref[:30000])
# what the reader sends while a long body goes out is not another request, and its closing of its own side does not stop it
def blob_with(extra, half_close=False):
    s5 = socket.create_connection(("127.0.0.1", port), timeout=20)
    s5.sendall(("GET /api/v1/blob?n=400000 HTTP/1.1\r\nHost: PicoW\r\nX-MZPico: 1\r\n%s\r\n" % TOKEN).encode())
    time.sleep(.02)
    if extra: s5.sendall(extra)
    if half_close: s5.shutdown(socket.SHUT_WR)
    b5 = b""
    try:
        while (x := s5.recv(65536)): b5 += x
    except (ConnectionResetError, socket.timeout): b5 += b"<cut>"
    s5.close()
    return b5.partition(b"\r\n\r\n")[2]
check(blob_with(b"\r\n") == ref, "two bytes during the send")
r5 = blob_with(b"y" * 3000); check(r5 == ref, "3000 bytes during the send", len(r5), r5[-12:])
check(blob_with(b"", True) == ref, "a reader that closes its sending side")
# three at work: a fourth is refused, and served when one of them is done
slow = []
for _ in range(3):
    s6 = socket.create_connection(("127.0.0.1", port)); s6.sendall(("GET /api/v1/blob?n=400000 HTTP/1.1\r\nHost: PicoW\r\nX-MZPico: 1\r\n%s\r\n" % TOKEN).encode()); slow.append(s6)
time.sleep(.3)
check(get1("/api/v1/blob", n=10) == (0, b""), "a fourth connection with three at work")
for s6 in slow: s6.close()
c, b = blob(10)
check(c == 200 and b == ref[:10], "and after they are gone")
# a request half received is not a connection in reserve: it is not thrown out for a fourth
half = socket.create_connection(("127.0.0.1", port)); half.sendall(b"GET /api/v1/blob?n=7 HTTP/1.1\r\nHost: Pi")
idle2 = [socket.create_connection(("127.0.0.1", port)) for _ in range(2)]
time.sleep(.3)
c, b = get1("/api/v1/blob", n=9)
check(c == 200 and b == ref[:9], "the fourth takes an idle one's place")
half.sendall(("coW\r\nX-MZPico: 1\r\n%s\r\n" % TOKEN).encode())
bh = b""
try:
    while (x := half.recv(65536)): bh += x
except (ConnectionResetError, socket.timeout): bh += b"<cut>"
check(bh.partition(b"\r\n\r\n")[2] == ref[:7], "the half-received request is still answered", bh[-30:])
half.close()
for s4 in idle2: s4.close()
# at most three connections: idle ones in reserve give way, the fourth is still served
idle = [socket.create_connection(("127.0.0.1", port)) for _ in range(3)]
time.sleep(.3)
c, b = get1("/api/v1/blob", n=5000)
check(c == 200 and b == ref[:5000], "a request with three idle connections open", c)
for s4 in idle: s4.close()

# ---- a storm: listings and status from four threads while the polls come and go ----
do("idle", 1)
stop = False
bad = []
def storm(i):
    folder, count = ("sd:/games", 7) if i % 2 else ("sd:/big", 400)
    try:
        while not stop:
            c, k = listing(folder)
            # a whole answer for THIS folder, or one cut short when the polls stopped (no JSON then: its end is missing)
            if c == 200 and isinstance(k, bytes):
                if k.rstrip().endswith(b"]}"): bad.append(k[-80:])
            elif c == 200 and (k.get("path") != folder or len(k["entries"]) != count): bad.append((folder, k.get("path"), len(k["entries"])))
            if c not in (200, 500, 503): bad.append(c)
            status()
    except Exception as e:                  # a thread's exception is not the test's unless it is kept
        bad.append(repr(e))
ts = [threading.Thread(target=storm, args=(i,)) for i in range(4)]
for t in ts: t.start()
for n in range(12):
    time.sleep(.15); do("idle", n % 4 != 3, 500 * (n % 3))
stop = True
for t in ts: t.join()
do("idle", 1)
check(not bad, bad[:3])
c, k = listing("sd:/games")
for _ in range(200):
    if c == 200: break
    time.sleep(.02); c, k = listing("sd:/games")
check(c == 200 and len(k["entries"]) == 7)
check(do("net").split()[1] in ("0", "1"), "connections left open:", do("net"))

card.stdin.close()
rc = card.wait(timeout=30)
check(rc == 0, "the card ended with", rc)
print("web_job (%s): %d checks, %d failures" % (sys.argv[2], checks, fails))
sys.exit(1 if fails else 0)
