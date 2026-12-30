"""See run.sh: test.py CARD NAME"""
import json, socket, subprocess, sys, threading, time, urllib.parse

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
    s.sendall(("GET %s HTTP/1.1\r\nHost: PicoW\r\nX-MZPico: 1\r\n\r\n" % u).encode())
    b = b""
    try:
        while (x := s.recv(65536)): b += x
    except socket.timeout: b += b"<cut>"
    except ConnectionResetError:            # before any byte: turned away, get() comes again
        if b: b += b"<cut>"
    s.close()
    h, _, t = b.partition(b"\r\n\r\n")
    return int(h.split()[1]) if h.startswith(b"HTTP/") else 0, t
def post(url):
    s = socket.create_connection(("127.0.0.1", port), timeout=20)
    s.sendall(("POST %s HTTP/1.1\r\nHost: PicoW\r\nX-MZPico: 1\r\nContent-Length: 0\r\n\r\n" % url).encode())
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

# ---- nobody polls: the MZ-800 runs a program ----
st = status()
check(st["mz"] == "program" and st["job"] is False, st)
c, j = listing("sd:/")
check(c == 503 and j["error"] == "busy", c, j)

# ---- the MZ-800 in the menu ----
do("idle", 1)
time.sleep(.05)
check(status()["mz"] == "ours")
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
check(status()["jobs_done"] == 3)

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
s = socket.create_connection(("127.0.0.1", port)); s.sendall(b"GET /api/v1/files?path=sd:/big HTTP/1.1\r\nHost: PicoW\r\nX-MZPico: 1\r\n\r\n")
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
s2.sendall(b"GET /api/v1/files?path=sd:/big HTTP/1.1\r\nHost: PicoW\r\nX-MZPico: 1\r\n\r\n")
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
check(c == 200 and [p["n"] for p in j["pages"]] == ["Card", "Exit"], c, j)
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
s3 = socket.create_connection(("127.0.0.1", port)); s3.sendall(b"GET /api/v1/blob?n=400000 HTTP/1.1\r\nHost: PicoW\r\nX-MZPico: 1\r\n\r\n"); s3.recv(1000); s3.close()
c, b = blob(30000)
check(c == 200 and b == ref[:30000])
# what the reader sends while a long body goes out is not another request, and its closing of its own side does not stop it
def blob_with(extra, half_close=False):
    s5 = socket.create_connection(("127.0.0.1", port), timeout=20)
    s5.sendall(b"GET /api/v1/blob?n=400000 HTTP/1.1\r\nHost: PicoW\r\nX-MZPico: 1\r\n\r\n")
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
    s6 = socket.create_connection(("127.0.0.1", port)); s6.sendall(b"GET /api/v1/blob?n=400000 HTTP/1.1\r\nHost: PicoW\r\nX-MZPico: 1\r\n\r\n"); slow.append(s6)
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
half.sendall(b"coW\r\nX-MZPico: 1\r\n\r\n")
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
