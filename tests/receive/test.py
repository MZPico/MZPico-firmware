"""See run.sh: test.py CARD NAME"""
import http.client, json, os, socket, subprocess, sys, threading, time, urllib.parse, zlib

checks = fails = 0
def check(c, *say):
    global checks, fails
    checks += 1
    if not c:
        fails += 1
        print("FAIL line %d:" % sys._getframe(1).f_lineno, *say)

def boot():
    global card, port
    card = subprocess.Popen([sys.argv[1]], stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True)
    while not (l := card.stdout.readline()).startswith("port "): assert l, "the card did not start"
    port = int(l.split()[1])
boot()
lock = threading.Lock()
def do(*a):
    with lock:
        card.stdin.write("\t".join(map(str, a)) + "\n"); card.stdin.flush()
        return card.stdout.readline().rstrip("\n")
def start(folder="sd:/", keep="-", fixed=0):
    for _ in range(200):                      # core 0 has to notice the end of the last one
        r = do("start", folder, keep, fixed)
        if r != "Still busy, try again": break
        time.sleep(.005)
    time.sleep(.05)
    return r
def sum_of(b): return "%d %08x" % (len(b), zlib.crc32(b))
def ask(method, name, body=None, code="4567", **q):
    c = http.client.HTTPConnection("127.0.0.1", port, timeout=20)
    url = "/api/receive?" + urllib.parse.urlencode({"name": name, **q}, quote_via=urllib.parse.quote)
    c.request(method, url, body=body, headers={"X-MZPico": "1", **({"X-Code": code} if code else {})})
    r = c.getresponse(); t = r.read(); c.close()
    return r.status, json.loads(t)["result"]
def put(name, body, **q): return ask("PUT", name, body, **q)
def maybe(name, size, **q): return ask("POST", name, None, size=size, **q)
def until(f, sec=10):
    end = time.time() + sec
    while time.time() < end:
        if f(): return True
        time.sleep(.01)
    return False
def raw(data):
    s = socket.create_connection(("127.0.0.1", port), timeout=20); s.sendall(data); return s
def rest(s):
    b = b""
    try:
        while (x := s.recv(65536)):
            b += x
            h, _, t = b.partition(b"\r\n\r\n")
            if b"Content-Length: " in h and len(t) >= int(h.split(b"Content-Length: ")[1].split(b"\r")[0]): break
    except ConnectionResetError: b += b"<reset>"
    s.close(); return b
def head(name, n, extra=b""): return b"PUT /api/receive?name=%s HTTP/1.1\r\nHost: PicoW\r\nX-MZPico: 1\r\nX-Code: 4567\r\n%sContent-Length: %d\r\n\r\n" % (name, extra, n)
rnd = os.urandom

# the page, and nothing without Start
c = http.client.HTTPConnection("127.0.0.1", port, timeout=20); c.request("GET", "/send"); r = c.getresponse(); t = r.read().decode()
check(r.status == 200 and "<title>MZPico: send files" in t and t.rstrip().endswith("</script>"), r.status)
check(put("a.mzf", b"x") == (503, "closed"))
check(put("a.mzf", rnd(300000)) == (503, "closed"), "answered although the body is still coming")

check(start() == "ok" and do("text") == "on Code 4567: waiting", do("text"))
for n in (0, 1, 127, 128, 511, 512, 513, 4095, 4096, 5840, 8192, 16384, 16385, 100001, 700000):
    b = rnd(n)
    check(put("f%d.bin" % n, b) == (200, "ok") and do("sum", "sd:/f%d.bin" % n) == sum_of(b), n, do("sum", "sd:/f%d.bin" % n))
    do("rm", "sd:/f%d.bin" % n)
check(do("files") == "15" and do("text") == "on Code 4567: 15 files here" and do("ls", "sd:/") == "", do("text"), do("ls", "sd:/"))

# replace, only when told to
b1, b2 = rnd(5000), rnd(3000)
check(maybe("Game one.mzf", 5000) == (200, "ok") and do("ls", "sd:/") == "", "asking leaves nothing")
check(put("Game one.mzf", b1) == (200, "ok"))
check(maybe("GAME ONE.MZF", 3000) == (409, "exists") and put("Game one.mzf", b2) == (409, "exists") and do("sum", "sd:/Game one.mzf") == sum_of(b1))
check(maybe("Game one.mzf", 3000, replace=1) == (200, "ok") and do("sum", "sd:/Game one.mzf") == sum_of(b1))
check(put("Game one.mzf", b2, replace=1) == (200, "ok") and do("sum", "sd:/Game one.mzf") == sum_of(b2) and do("ls", "sd:/") == "Game one.mzf|", do("ls", "sd:/"))
do("lock", "sd:/Game one.mzf")
check(put("Game one.mzf", b1, replace=1) == (423, "in_use"))
do("unlock")
do("mkdir", "sd:/games")
check(put("games", b1, replace=1) == (423, "in_use") and "games" in do("ls", "sd:/"), "an empty folder must not be replaced")

# names
for n in ("", ".", "..", "../x", "a/b", "a\\b", "a:b", "a*", "a?", 'a"', "a<", "a|", " a", "a ", "a.", "a\tb", "\u017elu\u0165", "mzpico-receive.tmp"):
    check(put(n, b"1") == (400, "bad_name"), repr(n), put(n, b"1"))
for n in ("a+b & c=d%20.mzf", "#1.mzf", "A" * 55 + ".mzf"):
    check(put(n, b"1") == (200, "ok") and do("sum", "sd:/" + n) == sum_of(b"1"), n); do("rm", "sd:/" + n)
check(put("A" * 56 + ".mzf", b"1") == (400, "too_long") and put("A" * 200, b"1")[0] == 400)
check(do("text").startswith("on Code 4567: "), do("text"))

# too big: said at once, and the answer arrives although the body is under way
check(maybe("big", 5 << 20) == (507, "full") and put("big", rnd(5 << 20)) == (507, "full"), "full")
check("big" not in do("ls", "sd:/") and "tmp" not in do("ls", "sd:/"), do("ls", "sd:/"))
check(maybe("big", 4294967295) == (507, "full"))
# the storage fails
do("bad", 40)
r = put("bad.bin", rnd(300000)); do("bad", -1)
check(r == (500, "failed"), r, do("free"))
b = rnd(20000)
check(put("next.bin", b) == (200, "ok") and do("sum", "sd:/next.bin") == sum_of(b), "after a failure")

# broken off
s = raw(head(b"half.bin", 100000) + rnd(30000))
check(until(lambda: " half.bin " in do("text")), do("text"))
s.close()
check(until(lambda: "broken off" in do("text")) and "half" not in do("ls", "sd:/") and "tmp" not in do("ls", "sd:/"), do("text"), do("ls", "sd:/"))
# the PC goes silent
s = raw(head(b"half.bin", 100000) + rnd(30000))
until(lambda: "half.bin 2" in do("text") or "half.bin 3" in do("text")); time.sleep(.2)
for _ in range(20): do("skip", 2000); time.sleep(.02)
check(until(lambda: "broken off" in do("text")), do("text")); rest(s)
# a request in many small pieces, its body with the head or byte by byte; more than was announced
b = rnd(3000); s = raw(b"")
for x in head(b"slow.bin", 3000): s.send(bytes([x]))
for i in range(0, 3000, 7): s.send(b[i:i + 7])
check(b"200 OK" in rest(s) and do("sum", "sd:/slow.bin") == sum_of(b))
s = raw(head(b"more.bin", 10) + b"0123456789and more"); rest(s)
check(until(lambda: do("sum", "sd:/more.bin") == sum_of(b"0123456789")), do("sum", "sd:/more.bin"))
# heads
check(b"411" in rest(raw(b"PUT /api/receive?name=x HTTP/1.1\r\nHost: PicoW\r\nX-MZPico: 1\r\nX-Code: 4567\r\n\r\n")))
check(b"200 OK" in rest(raw(head(b"cookie.bin", 3, b"Cookie: " + b"c" * 1700 + b"\r\n") + b"abc")) and do("sum", "sd:/cookie.bin") == sum_of(b"abc"))
s = raw(b"GET / HTTP/1.1\r\nHost: PicoW\r\nCookie: " + b"c" * 5000 + b"\r\n\r\n"); check(b"413" in rest(s))
# another site's page may not send: its preflight is not answered as one, its call lacks the header,
# and a name that is not the card's is turned away whatever it asks for
r = rest(raw(b"OPTIONS /api/receive?name=x HTTP/1.1\r\nHost: PicoW\r\nOrigin: http://evil.example\r\nAccess-Control-Request-Headers: x-mzpico\r\n\r\n"))
check(b" 403 " in r.split(b"\r\n")[0] and b"Access-Control" not in r, r[:80])
check(b" 403 " in rest(raw(b"PUT /api/receive?name=x HTTP/1.1\r\nHost: PicoW\r\nX-Code: 4567\r\nContent-Length: 1\r\n\r\nx")).split(b"\r\n")[0], "no X-MZPico")
check(b" 403 " in rest(raw(b"PUT /api/receive?name=x HTTP/1.1\r\nHost: PicoW\r\nX-MZPico: 1\r\nOrigin: http://evil.example\r\nX-Code: 4567\r\nContent-Length: 1\r\n\r\nx")).split(b"\r\n")[0], "a foreign Origin")
check(b" 403 " in rest(raw(b"GET / HTTP/1.1\r\nHost: evil.example\r\n\r\n")).split(b"\r\n")[0], "a foreign Host")
check(b" 403 " in rest(raw(b"GET / HTTP/1.1\r\n\r\n")).split(b"\r\n")[0], "no Host")
check(b" 403 " in rest(raw(b"GET / HTTP/1.1\r\nHost: PicoW.evil.example\r\n\r\n")).split(b"\r\n")[0], "the card's name as a part of another")
for h in (b"127.0.0.1", b"127.0.0.1:8080", b"picow", b"PicoW.local", b"picow.lan:80", b"mzpico.local"):
    check(b" 200 " in rest(raw(b"GET / HTTP/1.1\r\nHost: " + h + b"\r\n\r\n")).split(b"\r\n")[0], h)
check(b" 200 " in rest(raw(b"GET /api/ping HTTP/1.1\r\nHost: PicoW\r\nX-MZPico: 1\r\nOrigin: http://picow\r\n\r\n")).split(b"\r\n")[0], "the card's own Origin")
check(b" 403 " in rest(raw(b"GET /api/ping HTTP/1.1\r\nHost: PicoW\r\nX-MZPico: 10\r\n\r\n")).split(b"\r\n")[0], "X-MZPico: 10 is not 1")
# no GET changes anything
for u in (b"/api/command?cmd=x", b"/api/ramdisk/clear", b"/api/ramdisk/relearn"):
    check(b" 404 " in rest(raw(b"GET " + u + b" HTTP/1.1\r\nHost: PicoW\r\nX-MZPico: 1\r\n\r\n")).split(b"\r\n")[0], u)
# the header counts only where headers are: not in a body made to look like one
check(b" 403 " in rest(raw(b"POST /api/ramdisk/clear HTTP/1.1\r\nHost: PicoW\r\nContent-Type: text/plain\r\nContent-Length: 13\r\n\r\nX-MZPico: 1\r\n")).split(b"\r\n")[0], "X-MZPico in the body")
check(b" 403 " in rest(raw(b"GET / HTTP/1.1\r\nContent-Length: 13\r\n\r\nHost: PicoW\r\n")).split(b"\r\n")[0], "Host in the body")
# turned away with a file still coming: the answer arrives, not a reset (a tab of the old page, left open)
s = raw(b"PUT /api/receive?name=big.bin HTTP/1.1\r\nHost: PicoW\r\nX-Code: 4567\r\nContent-Length: 300000\r\n\r\n")
try:
    s.sendall(b"z" * 300000); sent_all = True
except (BrokenPipeError, ConnectionResetError): sent_all = False
r = rest(s)
check(sent_all and b" 403 " in r.split(b"\r\n")[0] and b'"result":"failed"' in r and b"Reload" in r, sent_all, r[:60], r[-90:])
check(b" 414 " in rest(raw(b"GET /" + b"a" * 400 + b" HTTP/1.1\r\nHost: PicoW\r\n\r\n")).split(b"\r\n")[0], "a target too long")
# two at a time: the second waits for no one
s = raw(head(b"one.bin", 100000) + rnd(1000)); until(lambda: "one.bin" in do("text"))
check(put("two.bin", b"2") == (503, "busy")); s.close(); until(lambda: "broken off" in do("text"))
check(put("two.bin", b"2") == (200, "ok"))
# curl's way
if subprocess.run(["which", "curl"], capture_output=True).returncode == 0:
    p = "/tmp/receive_test_%d" % os.getpid(); b = rnd(1500000); open(p, "wb").write(b)
    o = subprocess.run(["curl", "-s", "-T", p, "-H", "X-MZPico: 1", "-H", "X-Code: 4567", "http://127.0.0.1:%d/api/receive?name=curl.bin" % port], capture_output=True, text=True).stdout
    check('"ok"' in o and "tmp" not in do("ls", "sd:/") and do("sum", "sd:/curl.bin") == sum_of(b), o, do("free")); os.unlink(p)
# connections a browser keeps in reserve do not take all five
idle = [raw(b"") for _ in range(4)]; time.sleep(.2)
for _ in range(10): do("skip", 2000); time.sleep(.03)
check(put("idle.bin", b"i") == (200, "ok"), "reserved connections")
for s in idle: s.close()

# ESC in the middle, then again
s = raw(head(b"esc.bin", 100000) + rnd(30000)); until(lambda: "esc.bin" in do("text"))
do("stop"); a = rest(s)
check(b"closed" in a and "tmp" not in do("ls", "sd:/"), a, do("ls", "sd:/"))
check(put("a.mzf", b"x") == (503, "closed"))
# a Z80 reset in the middle; what is left is overwritten by the next file
check(start("sd:/games") == "ok")
s = raw(head(b"rst.bin", 100000) + rnd(30000)); until(lambda: "rst.bin" in do("text"))
do("stop", "reset"); rest(s)
check(start("sd:/games") == "ok" and put("g.mzf", b1) == (200, "ok") and do("sum", "sd:/games/g.mzf") == sum_of(b1) and "tmp" not in do("ls", "sd:/"), do("ls", "sd:/"))
# the Z80 does not ask any more, without a word
do("asking", 0); do("skip", 16000)
check(put("a.mzf", b"x") == (503, "closed")); do("asking", 1); time.sleep(.05)
check(put("a.mzf", b"x") == (200, "ok"))
# the WiFi goes away in the middle
s = raw(head(b"wifi.bin", 100000) + rnd(30000)); until(lambda: "wifi.bin" in do("text"))
do("down"); check(until(lambda: "broken off" in do("text")), do("text")); s.close()
do("stop")

# ... it was the listener too: no more connections, so a new card
card.stdin.close(); check(card.wait(20) == 0, "exit code")
boot()
# flash:, the file with unsaved changes, a folder a drive shows
check(start("flash:/", "flash:/mzpico.ini") == "ok")
check(put("mzpico.ini", b"a") == (200, "ok") and put("mzpico.ini", b"b", replace=1) == (409, "unsaved") and do("sum", "flash:/mzpico.ini") == sum_of(b"a"))
do("mkdir", "sd:/disk"); check(start("sd:/disk/", "-", 1) == "ok" and put("n.mzf", b"a") == (200, "ok") and put("n.mzf", b"b", replace=1) == (423, "in_use"))
check(do("sum", "sd:/disk/n.mzf") == sum_of(b"a"))
deep = "sd:/" + "d" * 40; do("mkdir", deep); start(deep)
check(put("A" * 20, b"1") == (400, "too_long") and put("A" * 18, b"1") == (200, "ok"))
check(start("sd:/none") == "ok" and put("x", b"1") == (500, "failed"))
# slow storage: the browser waits
start(); do("slow", 20000); b = rnd(200000)
check(put("slow.bin", b) == (200, "ok") and do("sum", "sd:/slow.bin") == sum_of(b)); do("slow", 0)
# codes: ten wrong ones close it
check(ask("POST", "x", code=None, size=1) == (403, "code") and ask("PUT", "x", rnd(200000), code="1111") == (403, "code") and ask("POST", "x", code="45678", size=1) == (403, "code"))
for _ in range(7): ask("POST", "x", code="0000", size=1)
check(until(lambda: do("text") == "off Too many wrong codes"), do("text"))
check(ask("POST", "x", size=1) == (503, "closed") and start() == "ok" and ask("POST", "x", size=1) == (200, "ok"), "a new start")
check(until(lambda: do("net") == "0 0"), "left over:", do("net"))
card.stdin.close(); check(card.wait(20) == 0, "exit code")
print("receive (%s): %d checks, %d failures" % (sys.argv[2], checks, fails))
sys.exit(fails != 0)
