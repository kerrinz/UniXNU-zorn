#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause-Patent
"""Build K80 SM8650 source storage archive (libZornStorage27.a) for arm64e iOS 27 (24A446).

Compiles public IOBlockStorageDevice (late-registered as UniXNUBlockStorageDevice),
ZornUfs27 (read-only SM8650 UFS + SHNGROOT v1/v2 + VerifiedRoot), official NativeRamBlock,
VerifiedRoot C/XNU crypto, and RootPolicies/RootBinding adapters.
"""
import argparse
import hashlib
import importlib.util
import json
import os
from pathlib import Path
import struct
import subprocess
import sys

ROOT = Path.cwd()
STATE = ROOT.parents[1] / "state.json"
DEVICE = Path(os.environ.get("UNIXNU_DEVICE") or json.loads(STATE.read_text())["device"]).resolve()
OUT = ROOT / "build/zorn-storage27"
OUT.mkdir(parents=True, exist_ok=True)

sys.path.insert(0, str(ROOT / "scripts"))
from kernel_target import ARCH, IOS_VERSION, TRIPLE, check_object
from unixnu.util import tool


def load_helper(name, path):
    spec = importlib.util.spec_from_file_location(name, path)
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


def sha256(path):
    return hashlib.sha256(Path(path).read_bytes()).hexdigest()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--policy-dir", type=Path,
                        help="Directory with OS/ and SystemOS/ verified policies")
    args = parser.parse_args()

    if ARCH != "arm64e" or not IOS_VERSION.startswith("27."):
        raise SystemExit(f"build-zorn-storage27.py requires arm64e iOS 27, got {ARCH} {IOS_VERSION}")

    policy_dir = args.policy_dir
    if policy_dir is None and os.environ.get("ZORN_IOS27_POLICY_DIR"):
        policy_dir = Path(os.environ["ZORN_IOS27_POLICY_DIR"])
    if policy_dir is None:
        for cand in (ROOT.parents[3] / "verified-root", ROOT / "build/verified-root-24A446"):
            if (cand / "OS/trusted-key.bin").is_file():
                policy_dir = cand
                break
    if policy_dir is None or not (policy_dir / "OS/trusted-key.bin").is_file():
        raise SystemExit("VerifiedRoot policy directory not found; set ZORN_IOS27_POLICY_DIR or --policy-dir")
    policy_dir = policy_dir.resolve()

    build_helper = load_helper("source_compile", ROOT / "scripts/build-sheng-source-drivers.py")
    headers_helper = load_helper("source_headers", ROOT / "scripts/prepare-storage-headers.py")

    storage_ref = (ROOT / "refer/IOStorageFamily").resolve()
    header_report = headers_helper.prepare(storage_ref, "7edb88fbae296fb7c8ce2f64e115e116e566d51c", OUT / "headers")

    selected = ["OS", "SystemOS"]
    key = (policy_dir / "OS/trusted-key.bin").read_bytes()
    if len(key) != 395 or any(key != (policy_dir / name / "trusted-key.bin").read_bytes() for name in selected):
        raise SystemExit("OS and SystemOS policies must share one 395-byte owner trusted-key.bin")

    expected = {
        "OS": (os.environ.get("UNIXNU_ROOT_OS_SHA256"), (os.environ.get("UNIXNU_ROOT_OS_UUID") or "").upper()),
        "SystemOS": (os.environ.get("UNIXNU_ROOT_SYSTEMOS_SHA256"), (os.environ.get("UNIXNU_ROOT_SYSTEMOS_UUID") or "").upper()),
    }
    headers_list = []
    for name in selected:
        tdir = policy_dir / name
        ver = json.loads((tdir / "verification.json").read_text())
        exp_sha, exp_uuid = expected[name]
        if not exp_sha or not exp_uuid:
            raise SystemExit(f"Missing UNIXNU_ROOT_{name.upper()}_SHA256/UUID in environment")
        if (not ver.get("real_c_signature_and_block_verification") or
                ver["image_sha256"] != exp_sha or ver["volume_uuid"] != exp_uuid or
                ver["trusted_key_sha256"] != hashlib.sha256(key).hexdigest()):
            raise SystemExit(f"{name}: verification.json does not match active profile pins or owner key")
        hdr_path = tdir / "manifest.header.bin"
        hdr = hdr_path.read_bytes() if hdr_path.is_file() else (tdir / "manifest.bin").read_bytes()[:544]
        if len(hdr) != 544 or hdr[56:88].hex() != exp_sha:
            raise SystemExit(f"{name}: 544-byte signed policy header invalid")
        headers_list.append(hdr)

    cursor = 32 + 16 * len(headers_list)
    table = bytearray()
    for hdr in headers_list:
        table += struct.pack("<QQ", cursor, len(hdr))
        cursor += len(hdr)
    bundle = struct.pack("<8sQQQ", b"VROOTB01", 1, len(headers_list), cursor) + table + b"".join(headers_list)
    (OUT / "root-policies.bin").write_bytes(bundle)

    anchor = OUT / "RootAnchor.c"
    anchor.write_text("#include <stdint.h>\nconst uint8_t verified_root_key[395] = {" +
                      ",".join(str(b) for b in key) + "};\n")

    base_cpp = OUT / "IOBlockStorageDevice.cpp"
    orig_cpp = (storage_ref / "IOBlockStorageDevice.cpp").read_text()
    macro = "OSDefineMetaClassAndAbstractStructors(IOBlockStorageDevice,IOService)"
    if orig_cpp.count(macro) != 1:
        raise SystemExit("Pinned IOBlockStorageDevice registration macro changed")
    base_cpp.write_text(orig_cpp.replace(macro, """
extern "C" const OSMetaClass *native_source_storage_parent(void);
OSDefineMetaClassWithInit(IOBlockStorageDevice, IOService, )
IOBlockStorageDevice::MetaClass::MetaClass()
    : OSMetaClass("UniXNUBlockStorageDevice", native_source_storage_parent(), sizeof(IOBlockStorageDevice)) {}
OSDefineAbstractStructors(IOBlockStorageDevice, IOService)
OSDefineOperatorMethods(IOBlockStorageDevice)
"""))

    obj_root = ROOT / "build/xnu/ios-obj/DEVELOPMENT_ARM64_BCM2837"
    cpp_rec = json.loads((obj_root / "iokit/DEVELOPMENT/IOPlatformExpert.cpo.json").read_text().strip().rstrip(","))
    c_rec = json.loads((obj_root / "osfmk/DEVELOPMENT/startup.o.json").read_text().strip().rstrip(","))
    bsd_rec = json.loads((obj_root / "bsd/DEVELOPMENT/kern_exec.o.json").read_text().strip().rstrip(","))

    unixnu_root = (DEVICE / "../UniXNU").resolve()
    vr_dir = ROOT / "kits/VerifiedRoot" if (ROOT / "kits/VerifiedRoot/include").is_dir() else unixnu_root / "kits/VerifiedRoot"
    vblk_dir = ROOT / "drivers/VirtioMmioBlock" if (ROOT / "drivers/VirtioMmioBlock/VerifiedBlockPolicy.h").is_file() else unixnu_root / "drivers/VirtioMmioBlock"
    ram_dir = ROOT / "drivers/RamBlock" if (ROOT / "drivers/RamBlock/NativeRamBlock.cpp").is_file() else unixnu_root / "drivers/RamBlock"
    includes = [
        "-I", str(OUT / "headers/include"),
        "-I", str(vr_dir / "include"),
        "-I", str(vblk_dir),
        "-I", str(ram_dir),
        "-I", str(DEVICE / "native/ufs-read"),
        "-I", str(ROOT / ".cache/xnu-work/osfmk"),
    ]
    flags = [
        "-DNATIVE_UFS_SOURCE_API=1",
        "-DNATIVE_VERIFIED_BLOCK=1",
        "-DNATIVE_VERIFIED_BLOCK_MULTI_POLICY=1",
        "-DNATIVE_VERIFIED_POLICY_HANDOFF=1",
    ]

    sources = [
        base_cpp,
        DEVICE / "native/storage27/ZornUfs27.cpp",
        ram_dir / "NativeRamBlock.cpp",
        DEVICE / "native/storage27/ZornSourceStorage27.cpp",
        DEVICE / "native/storage27/ZornSourceRootPolicies27.cpp",
        DEVICE / "native/storage27/ZornSourceRootBinding27.cpp",
        DEVICE / "native/storage27/ZornLaunchdPolicy27.c",
        vr_dir / "src/verified_root.c",
        vr_dir / "adapters/xnu_crypto.c",
        anchor,
    ]

    objcopy = tool("llvm-objcopy")
    objects = []
    for src in sources:
        rec = (bsd_rec if src.name == "ZornLaunchdPolicy27.c" else c_rec) if src.suffix == ".c" else cpp_rec
        dst_obj = OUT / (src.stem + ".o")
        cmd = build_helper.compile_command(rec, src, dst_obj, includes, flags)
        if src == base_cpp:
            cmd.append("-Wno-error")
        res = subprocess.run(cmd, cwd=rec["directory"], stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
        (OUT / (src.stem + ".log")).write_text(res.stdout)
        if res.returncode:
            raise SystemExit(f"{src.name} compile failed:\n{res.stdout[-5000:]}")
        check_object(dst_obj.read_bytes(), src.name)
        if src.name in ("IOBlockStorageDevice.cpp", "ZornUfs27.cpp", "NativeRamBlock.cpp"):
            late = dst_obj.with_suffix(".late.o")
            subprocess.run([
                objcopy,
                "--remove-section=__DATA,__mod_init_func",
                f"--globalize-symbol=__GLOBAL__sub_I_{src.name}",
                str(dst_obj), str(late),
            ], check=True)
            dst_obj = late
        objects.append(dst_obj)

    archive = OUT / "libZornStorage27.a"
    archive.unlink(missing_ok=True)
    subprocess.run(["xcrun", "ar", "rcs", str(archive), *map(str, objects)], check=True)
    report = {
        "archive": str(archive),
        "archive_sha256": sha256(archive),
        "root_policies": str(OUT / "root-policies.bin"),
        "root_policies_sha256": sha256(OUT / "root-policies.bin"),
        "trusted_key_sha256": hashlib.sha256(key).hexdigest(),
        "target": TRIPLE,
        "headers": header_report,
    }
    (OUT / "report.json").write_text(json.dumps(report, indent=2) + "\n")
    print(f"ZornSourceStorage27: {TRIPLE} archive passed ({archive})")


if __name__ == "__main__":
    main()
