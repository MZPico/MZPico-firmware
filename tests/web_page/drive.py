#!/usr/bin/env python3
"""Starts the host card, lets its MZ-800 wait in Receive (the code is the key to the password), runs page.js on it"""
import subprocess, sys, time
card = subprocess.Popen([sys.argv[1]], stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True)
while not (l := card.stdout.readline()).startswith("port "): assert l, "the card did not start"
port = int(l.split()[1])
def do(*a):
    card.stdin.write("\t".join(map(str, a)) + "\n"); card.stdin.flush()
    return card.stdout.readline().rstrip("\n")
do("idle", 1, "")
do("mounts", "1:sd:/a.dsk\r2:\rQ:sd:/q.mzq\r")
assert do("start", "sd:/", "-", 0) == "ok"
time.sleep(.2)
r = subprocess.run(["node", "page.js", "../../web/index.html", str(port)])
# the card says at its end whether its network saw an error: let it end
card.stdin.close()
try: code = card.wait(timeout=10)
except subprocess.TimeoutExpired: card.kill(); code = 1; print("FAIL: the card did not end")
sys.exit(r.returncode or code)
