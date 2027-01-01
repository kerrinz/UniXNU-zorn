#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause-Patent
"""Build K80 QcaBluetooth from the selected UniXNU tree's locked sources."""
import argparse
import json
import os
from pathlib import Path
import subprocess
import sys

from zorn_xnu_compile import compile_from_record, load_recipe

root = Path.cwd()
device = Path(os.environ.get("UNIXNU_DEVICE") or
              json.loads((root.parents[1] / "state.json").read_text())["device"]).resolve()
sys.path.insert(0, str(root / "scripts"))
from kernel_target import ARCH, IOS_VERSION

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("--syntax-only", action="store_true", help="Check available sources without fetching or archiving")
args = parser.parse_args()
if ARCH != "arm64e" or not IOS_VERSION.startswith("27."):
    raise SystemExit("ZornBt27 requires arm64e iOS 27")
component = root / "drivers/QcaBluetooth"
if args.syntax_only and not (component / "include/qbt.h").is_file():
    component = device.parent / "out/zorn-official-ios27/feeds/QcaBluetooth"
if not (component / "include/qbt.h").is_file():
    raise SystemExit(f"Missing QcaBluetooth at {component}")

out = root / "build/zorn-bt27"
out.mkdir(parents=True, exist_ok=True)
archive = out / "libZornBt27.a"
if not args.syntax_only:
    archive.unlink(missing_ok=True)
    subprocess.run([sys.executable, component / "tools/prepare-linux.py"], check=True)

base = "build/xnu/ios-obj/DEVELOPMENT_ARM64_BCM2837/"
cxx = load_recipe(base + "iokit/DEVELOPMENT/IOPlatformExpert.cpo.json")
c = load_recipe(base + "bsd/DEVELOPMENT/kern_exec.o.json")
board = device / "native/bt27"
linux = component / "out/linux"
flags = ["-I" + str(d) for d in (board, device / "native/wifi27", device / "native/ufs-read", component / "include",
                                 component / "src", component / "shim", linux)]
sources = [board / "ZornBtProbe27.cpp", board / "ZornBtFirmware27.c",
           component / "src/qbt_core.c", component / "src/qbt_geni.c",
           component / "src/qbt_transport.c"]
if args.syntax_only and not (linux / "btqca.c").exists():
    print("Skipping qbt_linux.c and btqca.c (locked Linux sources unavailable)")
else:
    sources.extend([component / "src/qbt_linux.c", linux / "btqca.c"])
objects = []
for src in sources:
    obj = out / (src.stem + ".o")
    compile_from_record(cxx if src.suffix == ".cpp" else c, src, obj,
                        flags + (["-fsyntax-only"] if args.syntax_only else []))
    objects.append(obj)
if not args.syntax_only:
    subprocess.run(["xcrun", "ar", "rcs", archive, *objects], check=True)
    print(f"ZornBt27 archived {len(objects)} objects in {archive}")
