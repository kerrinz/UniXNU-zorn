#!/usr/bin/env python3
"""Recompile the bounded retained Data UFS reader using the exact v571 arm64e recipe."""
import argparse
import hashlib
import json
from pathlib import Path
import runpy
import shutil
import subprocess

HERE = Path(__file__).resolve().parent
DEVICE = HERE.parents[2]


def read(path):
    return json.loads(path.read_text())


def sha(path):
    with path.open("rb") as stream:
        return hashlib.file_digest(stream, "sha256").hexdigest()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("out", type=Path)
    parser.add_argument("--device-view", action="store_true", help="Link the read-only mdev binding")
    args = parser.parse_args()
    out = args.out.resolve()
    candidate = read(DEVICE / "docs/evidence/k80-gpu-v571-dedicated-cadence-offline-2026-11-22.json")
    row = candidate["link_receipt"]
    receipt = Path(row["path"])
    if sha(receipt) != row["sha256"]:
        raise ValueError("The v571 native receipt differs")
    link_inputs = read(receipt)["link_objects"]
    kernel_parent = Path(candidate["kernel"]["path"])
    if sha(kernel_parent) != candidate["kernel"]["sha256"]:
        raise ValueError("The v571 kernel differs")
    core, = [Path(name) for name in link_inputs if name.endswith("-ZornUfsCore26.cpo")]
    if sha(core) != link_inputs[str(core)]:
        raise ValueError("The linked v571 UFS core differs")

    recipe_path = Path(str(core) + ".command.json")
    recipe = read(recipe_path)
    command = list(recipe["arguments"])
    origin, = [Path(part) for part in command if part.endswith("/ZornUfsCore26.cpp")]
    original = origin.read_text()
    baseline_dependencies = core.with_suffix(".d").read_text().partition(":")[2].split()
    gpt_header, = [Path(name) for name in baseline_dependencies if name.endswith("/ZornPlatformGptPins26.h")]
    if sha(gpt_header) != candidate["actual_linked_gpt_header"]["sha256"]:
        raise ValueError("The reviewed native GPT policy differs")
    original = original.replace('#include "ZornPlatformGptPins26.h"', f'#include "{gpt_header}"', 1)
    if sha(origin) != "04f072939955819edc8dddd8c902a72c2876998d71aa5efe839f92a3f7e1ed7e":
        raise ValueError("The linked v571 UFS source differs")
    if "--target=arm64e-apple-ios26.0.0" not in command:
        raise ValueError("The UFS recipe is not arm64e")

    out.mkdir()
    source = out / origin.name
    for filename in ("ZornRetainedData26.h", "ZornRetainedDataUfs26.inc"):
        shutil.copyfile(HERE / filename, out / filename)
    include = '#include "ZornPlatformRecordIo26.inc"'
    if original.count(include) != 1:
        raise ValueError("Cannot identify the locked UFS transport integration point")
    contents = (original.replace("namespace ZornUfsCore26 {", '#include "ZornRetainedData26.h"\n\nnamespace ZornUfsCore26 {', 1)
                      .replace(include, include + '\n#include "ZornRetainedDataUfs26.inc"', 1))
    added = {source, out / "ZornRetainedData26.h", out / "ZornRetainedDataUfs26.inc"}
    if args.device_view:
        driver = DEVICE.parent / "UniXNU/drivers/RamBlock"
        commit = subprocess.check_output(["git", "-C", driver, "rev-parse", "HEAD"], text=True).strip()
        if commit != "25c57e0e9b68bf452dd1986914525edc9d2320bc":
            raise ValueError("Expected the reviewed RamBlock seed and overlay implementation")
        for path in ("PersistOverlay.h", "SeedDisk.h", "SparseDisk.h"):
            obj = subprocess.check_output(["git", "-C", driver, "show", f"HEAD:{path}"])
            if hashlib.sha256(obj).hexdigest() != sha(driver / path):
                raise ValueError(f"RamBlock header differs from the pinned commit: {path}")
            added.add(driver / path)
        for path in ("ZornRetainedDataView26.h", "ZornRetainedDataDevice26.inc"):
            shutil.copyfile(HERE / path, out / path)
            added.add(out / path)
        native = DEVICE / "native/ufs-read"

        command.extend(["-I", str(driver), "-I", str(native)])
        contents += '\n#include "ZornRetainedDataDevice26.inc"\n'
    source.write_text(contents)
    command[command.index(str(origin))] = str(source)
    tools = runpy.run_path(str(DEVICE / "scripts/build-ios26-release.py"))
    result = out / core.name
    tools["new_output_paths"](command, result)
    (out / "compile.json").write_text(json.dumps(dict(arguments=command, cwd=recipe["cwd"]), indent=2) + "\n")
    with (out / "compile.log").open("wb") as log:
        subprocess.run(command, cwd=recipe["cwd"], stdout=log, stderr=subprocess.STDOUT, check=True)
    actual = result.with_suffix(".d").read_text().partition(":")[2].split()
    expected = set(baseline_dependencies) - {str(origin)}
    if args.device_view:
        indices = {}
        for name in ("ZornSha256.h", "sys/errno.h", "sys/memdev_ops.h"):
            item, = (Path(path) for path in actual if path.endswith("/" + name))
            indices[name] = item
            added.add(item)
        if sha(indices["ZornSha256.h"]) != sha(native / "ZornSha256.h"):
            raise ValueError("Compiled SHA-256 differs from the board source")
        memdev, = (Path(obj) for obj in link_inputs if obj.endswith("-memdev.o"))
        memdev_deps = set(memdev.with_suffix(".d").read_text().partition(":")[2].split())
        for name in ("sys/errno.h", "sys/memdev_ops.h"):
            baseline_header, = (Path(item) for item in memdev_deps if item.endswith("/" + name))
            if sha(indices[name]) != sha(baseline_header):
                raise ValueError("Compiled mdev ABI differs from the actual linked provider")
    if set(actual) != expected | {str(path) for path in added}:
        raise ValueError("Unexpected change in the effective UFS compile dependencies")
    link_path = Path(candidate["link_command"]["path"])
    if sha(link_path) != candidate["link_command"]["sha256"]:
        raise ValueError("The exact v571 link recipe differs")
    link = read(link_path)
    index = link.index("-filelist") + 1
    original_files = Path(link[index]).read_text().splitlines()
    direct_inputs = [arg for arg in link if arg in link_inputs]
    if len(original_files) + len(direct_inputs) != len(link_inputs) or set(original_files + direct_inputs) != set(link_inputs):
        raise ValueError("v571 link recipes and object ledger differ")
    for obj, digest in link_inputs.items():
        if sha(Path(obj)) != digest:
            raise ValueError(f"v571 linked input changed: {obj}")
    filelist = out / "link.filelist"
    filelist.write_text("".join(f"{result if name == str(core) else name}\n" for name in original_files))
    link = [str(result) if arg == str(core) else arg for arg in link]
    link[index] = str(filelist)
    kernel = out / "kernel.macho"
    link[link.index("-o") + 1] = str(kernel)
    (out / "link.json").write_text(json.dumps(link, indent=2) + "\n")
    with (out / "link.log").open("wb") as log:
        subprocess.run(link, cwd=out, stdout=log, stderr=subprocess.STDOUT, check=True)
    if subprocess.check_output(["xcrun", "nm", "-u", kernel]).strip():
        raise ValueError("Unexpected undefined symbols in the linked candidate")
    print(json.dumps(dict(kernel=str(kernel), kernel_sha256=sha(kernel), linked_objects=len(link_inputs), object=str(result), sha256=sha(result), origin_sha256=sha(origin),
                          baseline_receipt=row, compile_recipe_sha256=sha(recipe_path)), indent=2))


if __name__ == "__main__":
    main()
