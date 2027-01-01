# SPDX-License-Identifier: BSD-2-Clause-Patent
"""Replay XNU compilation records for board archive sources."""
import json
from pathlib import Path
import subprocess

ROOT = Path.cwd()


def load_recipe(rel_path: str) -> dict:
    return json.loads((ROOT / rel_path).read_text().strip().rstrip(","))


def compile_from_record(recipe: dict, src: Path, dst: Path, extra=()):
    cmd, args, i = [], recipe["arguments"], 0
    replaced = False
    while i < len(args):
        val = args[i]
        if val == recipe["file"]:
            cmd.append(str(src))
            replaced = True
        elif val == "-o":
            cmd += ["-o", str(dst)]
            i += 1
        elif val in ("-MF", "-MT", "-MQ", "-MJ"):
            i += 1
        elif val in ("-MD", "-MMD", "-MP"):
            pass
        elif val == "-Xclang" and i + 1 < len(args) and args[i + 1].startswith("-W"):
            i += 1
        elif not val.startswith("-W"):
            cmd.append(val)
        i += 1
    if not replaced:
        raise SystemExit(f"Compile record does not contain source argument: {recipe['file']}")
    cmd += [
        "-Os", "-mgeneral-regs-only",
        "-Wno-unused-parameter", "-Wno-c99-designator", "-Wno-reorder-init-list",
        "-Wno-deprecated-enum-enum-conversion", "-Wno-error", "-w",
        "-I", str(ROOT / ".cache/xnu-work/osfmk"),
        "-I", str(ROOT / ".cache/xnu-work/bsd"),
        *extra,
    ]
    subprocess.run(cmd, cwd=recipe["directory"], check=True, timeout=300)
