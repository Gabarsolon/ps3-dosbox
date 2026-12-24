#!/usr/bin/env python3
"""Makes a test copy of the application that can run the recompiler in RPCS3.

  python tools/rpcs3_test_self.py build/app/out/ps3-dosbox.elf EBOOT.BIN [--sdk <PS3DK folder>]

RPCS3 maps the text segment read-only, a console does not. This sets the
writable bit in a copy of the program header. For RPCS3 only, never pack it.
"""
import argparse
import os
import struct
import subprocess
import tempfile
from pathlib import Path

parser = argparse.ArgumentParser()
parser.add_argument("elf")
parser.add_argument("output")
parser.add_argument("--sdk", default=os.environ.get("PS3DK", r"D:\Tools\ps3dk\ps3-sdk-v0.26.0-windows-x86_64"))
args = parser.parse_args()

data = bytearray(Path(args.elf).read_bytes())
header = struct.unpack_from(">Q", data, 32)[0]
kind, flags = struct.unpack_from(">II", data, header)
if kind != 1 or not flags & 1:
    raise SystemExit("the first segment is not the program code")
struct.pack_into(">I", data, header + 4, flags | 2)
with tempfile.TemporaryDirectory() as folder:
    copy = Path(folder) / "test.elf"
    copy.write_bytes(data)
    subprocess.run([str(Path(args.sdk) / "bin/fself.exe"), str(copy), args.output], check=True)
