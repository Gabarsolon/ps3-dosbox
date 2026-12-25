#!/usr/bin/env python3
"""Builds the PS3 application and packs it into deliverables/PS3-DOSBox.pkg.

  python tools/build_ps3_app.py [--sdk <PS3DK folder>]

Needs PS3DK v0.26.0, CMake and Ninja. BENCH.COM is packed too if
build/dos/BENCH.COM exists (tests/dos/bench.asm, nasm).
"""
import argparse
import hashlib
import json
import os
import re
import shutil
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
TITLE = "DOSBox"
APP_ID = "PS3DOSBOX"
CONTENT_ID = "UP0001-PS3DOSBOX_00-PS3DOSBOX0000001"
BRANCH_RANGE = 32 * 1024 * 1024


def version():
    text = (ROOT / "app/source/app.h").read_text(encoding="utf-8")
    return re.search(r'APP_VERSION "([^"]+)"', text).group(1)


def check_layout(sdk, elf):
    """The recompiler needs its cache in the text segment, near the program code."""
    readelf = sdk / "ppu/bin/powerpc64-ps3-elf-readelf.exe"
    text = subprocess.run([str(readelf), "-SlW", str(elf)], capture_output=True, text=True, check=True).stdout
    sections = {m[1]: int(m[2], 16) for m in re.finditer(r"\] (\.\S+)\s+\w+\s+([0-9a-f]{16})", text)}
    cache = int(re.search(r"\.dosbox_codecache\s+NOBITS\s+\w+ \w+ (\w+)", text).group(1), 16)
    start = sections[".dosbox_codecache"]
    if start + cache - sections[".text"] >= BRANCH_RANGE:
        raise RuntimeError("the code cache is too far away from the program code")
    segment = re.search(r"^\s+00\s+(.*)$", text, re.M).group(1).split()
    if ".text" not in segment or ".dosbox_codecache" not in segment:
        raise RuntimeError("the code cache is not in the text segment")
    print(f"Code cache: {cache >> 20} MB at {start:#x}, in the text segment")


def main(sdk):
    env = os.environ.copy()
    env.update(PS3DK=str(sdk), PS3DEV=sdk.as_posix(), PSL1GHT=sdk.as_posix(), PYTHONDONTWRITEBYTECODE="1")
    env["PATH"] = os.pathsep.join([str(sdk / "bin"), str(sdk / "ppu/bin"), env.get("PATH", "")])

    def run(*command):
        result = subprocess.run([str(c) for c in command], cwd=ROOT, env=env, capture_output=True, text=True)
        if result.returncode:
            sys.exit(f"FAILED: {command[0]}\n{(result.stdout + result.stderr)[-4000:]}")

    build = ROOT / "build/release"
    run("cmake", "-S", ROOT / "app", "-B", build, "-G", "Ninja", "-DCMAKE_BUILD_TYPE=Release", "-DAUTOTEST=OFF",
        f"-DCMAKE_TOOLCHAIN_FILE={(sdk / 'cmake/ps3-ppu-toolchain.cmake').as_posix()}")
    run("cmake", "--build", build)
    elf = build / "out/ps3-dosbox.elf"
    check_layout(sdk, elf)

    staging = ROOT / "build/staging"
    if staging.exists():
        shutil.rmtree(staging)
    usrdir = staging / "USRDIR"
    (usrdir / "dos").mkdir(parents=True)
    run(sdk / "bin/make_self_npdrm.exe", elf, usrdir / "EBOOT.BIN", CONTENT_ID)
    # the app starts this one again after a game: see restart() in main.cpp
    run(sdk / "bin/make_self.exe", elf, usrdir / "DOSBOX.SELF")
    major, minor, patch = version().split(".")
    app_version = f"{int(major):02d}.{int(minor)}{int(patch)}"
    sfo = staging / "PARAM.SFO"
    run(sdk / "bin/sfo.exe", "--title", TITLE, "--appid", APP_ID, "-f", sdk / "bin/sfo.xml", sfo)
    run(sdk / "bin/sfo.exe", "set", sfo, f"APP_VER={app_version}", "--out", sfo)
    run(sdk / "bin/sfo.exe", "validate", sfo)
    shutil.copyfile(ROOT / "app/assets/ICON0.PNG", staging / "ICON0.PNG")
    shutil.copyfile(ROOT / "LICENSE", usrdir / "LICENSE.txt")
    bench = ROOT / "build/dos/BENCH.COM"
    if bench.exists():
        shutil.copyfile(bench, usrdir / "dos/BENCH.COM")
    else:
        print("note: build/dos/BENCH.COM is missing, packing without the CPU test")

    deliverables = ROOT / "deliverables"
    deliverables.mkdir(exist_ok=True)
    package = deliverables / "PS3-DOSBox.pkg"
    run(sdk / "bin/pkg.exe", "--contentid", CONTENT_ID, f"{staging}/", package)
    run(sdk / "bin/package_finalize.exe", package)

    # unpack the package again and compare every file
    from pkg_inspect import members
    packed = members(package)
    for file in (p for p in staging.rglob("*") if p.is_file()):
        name, original = file.relative_to(staging).as_posix(), file.read_bytes()
        data = packed[name]
        same = data == original or (name.endswith("EBOOT.BIN") and data.startswith(original)
                                    and not any(data[len(original):]))
        if not same:
            sys.exit(f"FAILED: {name} differs inside the package")
    digest = hashlib.sha256(package.read_bytes()).hexdigest()
    (deliverables / "SHA256SUMS.txt").write_text(f"{digest}  {package.name}\n", encoding="utf-8", newline="\n")
    (deliverables / "package_manifest.json").write_text(json.dumps({
        "title": TITLE, "app_id": APP_ID, "content_id": CONTENT_ID, "version": version(), "app_ver": app_version,
        "package": package.name, "size_bytes": package.stat().st_size, "sha256": digest,
        "files": [{"file": n, "bytes": len(b), "sha256": hashlib.sha256(b).hexdigest()} for n, b in sorted(packed.items())],
    }, indent=2) + "\n", encoding="utf-8", newline="\n")
    print(f"{package.name} {version()} {package.stat().st_size} bytes sha256 {digest}")


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("--sdk", default=os.environ.get("PS3DK", r"D:\Tools\ps3dk\ps3-sdk-v0.26.0-windows-x86_64"))
    main(Path(parser.parse_args().sdk).resolve())
