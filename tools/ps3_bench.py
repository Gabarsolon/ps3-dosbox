#!/usr/bin/env python3
"""Runs a test script (app/source/script.h) on a PS3 with webMAN MOD and prints the app's log.

  ps3_bench.py --host 192.168.x.x [--eboot EBOOT.BIN] script.txt [--timeout 300]
  ps3_bench.py --host 192.168.x.x --copy local_folder /dev_hdd0/dosbox/test/game

The console must be idle at the XMB. --eboot replaces only the program file of
the installed app; the first one replaced is kept next to the script as
EBOOT.before. Sign the new one under the name EBOOT.BIN: the name is part of the
signature (error 80029533 otherwise).
"""
import argparse, ftplib, hashlib, io, re, sys, time, urllib.request
from pathlib import Path

APP = "/dev_hdd0/game/PS3DOSBOX/USRDIR/EBOOT.BIN"
DATA = "/dev_hdd0/dosbox"
LOG = DATA + "/ps3-dosbox.log"

def http(host, path, timeout=10):
    with urllib.request.urlopen(f"http://{host}{path}", timeout=timeout) as r:
        return r.read().decode("latin-1")

def status(host):
    """(at the XMB?, CPU temperature), from webMAN's status page.
    Do not use /getmem.ps3mapi for this: its process list missed the running
    app, and the console hung right after such queries at the end of a run."""
    page = http(host, "/cpursx.ps3")
    t = re.search(r"CPU:\D{0,20}(\d+)", re.sub(r"<[^>]*>", " ", page))
    return "(XMB)" in page, int(t[1]) if t else 0

def idle(host): return status(host)[0]

class Ftp:
    """one connection at a time: the console's server drops parallel ones"""
    def __init__(self, host): self.f = ftplib.FTP(host, timeout=20, encoding="latin-1"); self.f.login()
    def __enter__(self): return self
    def __exit__(self, *a):
        try: self.f.quit()
        except Exception: self.f.close()
    def get(self, path):
        b = io.BytesIO(); self.f.retrbinary("RETR " + path, b.write); return b.getvalue()
    def put(self, path, data): self.f.storbinary("STOR " + path, io.BytesIO(data), 65536)

def copy(host, source, target):
    files = [p for p in sorted(source.rglob("*")) if p.is_file()]
    made = set()
    with Ftp(host) as c:
        for p in files:
            rel = p.relative_to(source).as_posix()
            parts = (target.strip("/") + "/" + rel).split("/")[:-1]
            for i in range(2, len(parts) + 1):
                d = "/" + "/".join(parts[:i])
                if d not in made:
                    made.add(d)
                    try: c.f.mkd(d)
                    except ftplib.Error: pass
            path = f"{target}/{rel}"
            try: same = c.f.size(path) == p.stat().st_size
            except ftplib.Error: same = False
            if not same: c.put(path, p.read_bytes())
    print(f"{len(files)} files in {target}")

def main():
    a = argparse.ArgumentParser()
    a.add_argument("--host", required=True); a.add_argument("--eboot", type=Path); a.add_argument("--copy", nargs=2)
    a.add_argument("--timeout", type=int, default=300); a.add_argument("script", type=Path, nargs="?")
    a = a.parse_args()
    if a.copy: return copy(a.host, Path(a.copy[0]), a.copy[1])
    if not idle(a.host): sys.exit("the console is not at the XMB")
    with Ftp(a.host) as c:
        if a.eboot:
            new, old = a.eboot.read_bytes(), c.get(APP)
            if new != old:
                keep = a.script.with_name("EBOOT.before")
                if not keep.exists(): keep.write_bytes(old)
                c.put(APP, new)
                if c.get(APP) != new:
                    c.put(APP, old); sys.exit("the upload of the program was damaged, old one restored")
            print("program", hashlib.sha256(new).hexdigest()[:12])
        try: c.f.delete(LOG)
        except ftplib.Error: pass
        c.put(DATA + "/test.txt", a.script.read_bytes().replace(b"\r", b""))
    if not idle(a.host): sys.exit("the console is not at the XMB anymore")
    http(a.host, "/play.ps3?PS3DOSBOX", 30)
    begin, text = time.time(), ""
    end, hottest = begin + a.timeout, 0
    while time.time() < end:
        time.sleep(8)
        try:
            with Ftp(a.host) as c: text = c.get(LOG).decode("latin-1")
        except Exception: pass
        if "test done" in text: break
        if time.time() - begin > 30:
            try: stopped, heat = status(a.host)
            except Exception: stopped, heat = False, 0
            hottest = max(hottest, heat)
            if stopped:
                print("the app is not running" if text else "the app did not start: look at the TV"); break
    print("\n".join(l for l in text.splitlines() if not l.startswith("Map:")))
    print(f"hottest CPU reading {hottest} C")
    for _ in range(6):
        time.sleep(5)
        try:
            if idle(a.host): print("back at the XMB"); return
        except Exception: pass
    sys.exit("not back at the XMB: look at the TV")

if __name__ == "__main__": main()
