#!/usr/bin/env python3
"""Plays the test scripts in tests/games on a PS3 without help and prints a table.

  test_games.py --host 192.168.x.x [--root /dev_hdd0/ROMS] [--out folder] [name ...]

The games have to be on the console already, in <root>/<folder line of the script>.
The console must be at the XMB with nothing open. A capture card gives a sheet of
pictures and the sound level of each run; before every start the TV picture is
compared with the one from the beginning and those in --xmb (pictures of the idle XMB
that somebody has looked at), and the tool stops if it looks different
(a message of the console must never be confirmed by accident, see AGENTS.md).
"""
import argparse, re, subprocess, sys, time
from pathlib import Path

from PIL import Image

sys.path.insert(0, str(Path(__file__).resolve().parent))
import ps3_bench as bench

GAMES = Path(__file__).resolve().parents[1] / "tests/games"
VIDEO, AUDIO = "USB3 Video", "Digital Audio Interface (USB3 Digital Audio)"

def ffmpeg(*args, timeout=30):
    return subprocess.run(["ffmpeg", "-hide_banner", "-y", *map(str, args)], capture_output=True, text=True,
                          errors="replace", timeout=timeout).stderr

def tv(path):
    path.unlink(missing_ok=True)
    ffmpeg("-f", "dshow", "-rtbufsize", "200M", "-i", f"video={VIDEO}", "-ss", 1, "-frames:v", 1, "-vf", "scale=960:540", path)
    if not path.exists(): sys.exit("no picture from the capture card: is it used by another program?")
    return Image.open(path).convert("L")

def xmb_icons(image):
    """the column of icons: the waves behind it move, the icons do not"""
    return [p for box in ((250, 120, 316, 165), (245, 225, 320, 275)) for p in image.crop(box).resize((24, 16)).tobytes()]

def same_xmb(a, b):
    a, b = xmb_icons(a), xmb_icons(b)
    return sum(abs(x - y) < 40 for x, y in zip(a, b)) / len(a)

def play(host, safe):
    """webMAN sometimes only moves the cursor to the app; then try again"""
    for _ in range(3):
        safe()
        bench.http(host, "/play.ps3?PS3DOSBOX", 30)
        begin = time.time()
        while time.time() - begin < 25:
            time.sleep(1)
            try:
                if not bench.idle(host): return
            except Exception: pass  # no answer while the app starts
    sys.exit("the app does not start, look at the TV")

def main():
    a = argparse.ArgumentParser()
    a.add_argument("--host", required=True); a.add_argument("--root", default="/dev_hdd0/ROMS")
    a.add_argument("--out", type=Path, default=Path("local_only/games_ps3")); a.add_argument("--cycles")
    a.add_argument("--record", type=int, default=75, help="seconds of TV picture per game"); a.add_argument("--xmb", type=Path); a.add_argument("names", nargs="*")
    a = a.parse_args()
    a.out.mkdir(parents=True, exist_ok=True)
    if not bench.idle(a.host): sys.exit("the console is not at the XMB")
    good = [tv(a.out / "xmb.png")] + [Image.open(p).convert("L") for p in (sorted(a.xmb.glob("*.png")) if a.xmb else [])]
    for name in a.names or sorted(p.stem for p in GAMES.glob("*.txt")):
        text = (GAMES / f"{name}.txt").read_text()
        folder, program = (re.search(rf"^{k} (.+)$", text, re.M)[1] for k in ("folder", "program"))
        keep = [l for l in text.splitlines() if not l.startswith(("#", "dir ", "folder ", "program ", "picture "))]
        if a.cycles: keep = [f"cycles {a.cycles}" if l.startswith("cycles ") else l for l in keep]
        script = "\n".join(keep + ["show 1", f"program {a.root}/{folder}/{program}"]) + "\n"
        def safe():
            now = tv(a.out / "before.png")
            like = max(same_xmb(g, now) for g in good)
            if like < .85 or not bench.idle(a.host): sys.exit(f"stopped before {name}: the TV shows something else ({like:.0%}), see {a.out / 'before.png'}")
        safe()
        with bench.Ftp(a.host) as c:
            try: c.f.delete(bench.LOG)
            except bench.ftplib.Error: pass
            c.put(bench.DATA + "/test.txt", script.encode())
        begin = time.time()
        play(a.host, safe)
        sheet = a.out / f"{name}.png"
        log = ffmpeg("-f", "dshow", "-rtbufsize", "300M", "-i", f"video={VIDEO}", "-f", "dshow", "-i", f"audio={AUDIO}", "-t", a.record,
                     "-map", "0:v", "-vf", f"fps=12/{a.record},scale=480:270,tile=4x3", "-frames:v", 1, sheet,
                     "-map", "1:a", "-t", a.record, "-af", "volumedetect", "-f", "null", "-", timeout=a.record + 40)
        loud = re.search(r"max_volume: (\S+) dB", log)
        text = ""
        while time.time() - begin < 240:
            try:
                with bench.Ftp(a.host) as c: text = c.get(bench.LOG).decode("latin-1")
                if bench.idle(a.host): break
            except Exception: pass
            time.sleep(4)
        else: sys.exit(f"{name}: not back at the XMB, look at the TV")
        (a.out / f"{name}.log").write_text(text)
        print(f"{name}: {'finished' if 'test done' in text else 'DID NOT FINISH'}, TV sound up to {loud[1] if loud else '?'} dB")
        for t in re.finditer(r"^test (\S+): .*? ([\d.]+)% speed, slowest frame ([\d.]+) ms.*?([\d.]+) cycles/ms.*?([\d.]+) pictures/s", text, re.M):
            print(f"  {t[1]:8} {t[2]:>6}% speed, {t[4]:>7} cycles/ms, {t[5]:>5} pictures/s, slowest frame {t[3]} ms", flush=True)
        time.sleep(6)

if __name__ == "__main__": main()
