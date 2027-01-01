#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause-Patent
"""Augment an iOS 27 NGPUADD2 GpuAddon with WCN7850 Wi-Fi userspace and firmware.

Stages:
  - 16 KiB-signed arm64e unixnu-wpa_supplicant -> wifi-bin/unixnu-wpa_supplicant
  - wpa_supplicant.conf -> etc/wifi/wpa_supplicant.conf
  - org.unixnu.wifi.supplicant.plist -> daemons/org.unixnu.wifi.supplicant.plist
  - Merged 16 KiB detached-signed OS launchd.plist -> xpc/launchd.plist{,.sig}
  - SHA-256-verified WCN7850 firmware -> firmware/ath12k/WCN7850/hw2.0/

Writes <out-addon>.json with all owner CDHashes (base GPU plugin + supplicant +
merged launchd.plist) for package-zorn-ios27-boot.py.
"""
from __future__ import annotations

import argparse
import hashlib
import json
from pathlib import Path
import plistlib
import re
import runpy
import shutil
import subprocess
import sys
import tempfile
import urllib.request

REPO = Path(__file__).resolve().parents[1]
WORKSPACE = REPO.parent
DEFAULT_GPU_CDHASH = "91ede4aba7a866b4b32b04d90a35d2e3de281d1d"
FIRMWARE_PREFIX = "firmware/ath12k/WCN7850/hw2.0"
FIRMWARE_REPO = "https://gitlab.com/kernel-firmware/linux-firmware"
FIRMWARE_REV = "a4ce85e98a33fa1021c31d1887fc2dffed27e8dd"
FIRMWARE_PINS = {
    "amss.bin": (6090816, "43aadfd3df887f27de74020273aee484bac6a31dd53068f91baf2a9b094d6a68"),
    "m3.bin": (299660, "0e72f44df7defc269fe92dcea25d4d409046c04b77d41c510c52879b3dfc1055"),
    "board-2.bin": (2431968, "6a98237c743d864773a547e81e23f0c6dc721dcd7331926bee7381e2152e00fd"),
}


def sha256_file(path: Path) -> str:
    with path.open("rb") as f:
        return hashlib.file_digest(f, "sha256").hexdigest()


def run(cmd, **kw):
    return subprocess.check_output([str(x) for x in cmd], **kw)


def verified_cdhash(target: Path, detached_sig: Path | None = None) -> str:
    cmd = ["codesign", "--verify", "--strict"]
    if detached_sig is not None:
        cmd += ["--detached", str(detached_sig)]
    cmd.append(str(target))
    subprocess.run(cmd, check=True)
    dcmd = ["codesign", "--display", "--verbose=4"]
    if detached_sig is not None:
        dcmd += ["--detached", str(detached_sig)]
    dcmd.append(str(target))
    out = subprocess.run(dcmd, check=True, capture_output=True, text=True).stderr
    m = re.search(r"^CDHash=([0-9a-f]{40})$", out, re.M)
    if not m:
        raise SystemExit(f"codesign reported no CDHash for {target}")
    return m.group(1)


def merge_launchd_cache(source: Path, daemons: Path, destination: Path) -> dict:
    original = plistlib.loads(source.read_bytes())
    merged = plistlib.loads(source.read_bytes())
    jobs = merged["LaunchDaemons"]
    added = []
    for path in sorted(daemons.glob("*.plist")):
        job = plistlib.loads(path.read_bytes())
        if not job["Label"].startswith("org.unixnu."):
            raise ValueError(f"owner service label required: {path}")
        key = "/System/Library/LaunchDaemons/" + path.name
        if key in jobs:
            raise ValueError(f"OS launchd cache already owns {key}")
        jobs[key] = job
        added.append(key)
    destination.parent.mkdir(parents=True, exist_ok=True)
    destination.write_bytes(plistlib.dumps(merged, fmt=plistlib.FMT_XML, sort_keys=False))
    subprocess.run(["plutil", "-convert", "binary1", str(destination)], check=True)
    if plistlib.loads(destination.read_bytes()) != merged:
        raise ValueError("merged launchd.plist binary1 round-trip mismatch")
    return {
        "source_sha256": sha256_file(source),
        "output_sha256": sha256_file(destination),
        "original_jobs": len(original["LaunchDaemons"]),
        "added_jobs": added,
    }


def stage_bt_userland(entries, meta, work: Path, daemon: Path, qbt: Path) -> None:
    expected = "cfd94854d0a2efd3ca4a2de6e55349f43fd0d274a4b8bfa9937f29d9f7208cb1"
    if sha256_file(daemon) != expected:
        raise ValueError("Expected stock 24A446 bluetoothd")
    # build-userland invokes build-type0 and the same NativeImage chain as patch-ios27.
    runtime = work / "userland"
    subprocess.run([sys.executable, "-B", qbt / "tools/build-userland.py", runtime,
                    "--bluetoothd", daemon, "--os", "ios27"], check=True)
    report = json.loads((runtime / "report.json").read_text())
    hashes = {}
    if any(name.startswith("bt-userland/") for name, _, _ in entries):
        raise ValueError("Use a Wi-Fi base without Bluetooth userland")
    for name in ("lib/QcaBTType0.dylib", "bin/BlueTool", "bin/bluetoothd"):
        path = runtime / name
        item = report["files"][name]
        cdhash = verified_cdhash(path)
        if cdhash != item["cdhash"] or sha256_file(path) != item["sha256"]:
            raise ValueError(f"Component output mismatch: {name}")
        target = "bt-userland/" + name
        entries.append((target, 0o755, path.read_bytes()))
        hashes[target] = cdhash

    # Both executable names exist on the lower volume. Probe a unique upper file.
    marker = "bt-userland/bin/QcaBluetooth.runtime"
    payload = (json.dumps(hashes, sort_keys=True) + "\n").encode()
    entries.append((marker, 0o644, payload))
    key = "xpc/launchd.plist"
    cache = work / "launchd.plist"
    sig = work / "launchd.plist.sig"
    files = {name: data for name, _, data in entries}
    cache.write_bytes(files[key])
    sig.write_bytes(files[key + ".sig"])
    old = verified_cdhash(cache, sig)
    if old != meta["launchd_cache_cdhash"] or old not in meta["cdhashes"]:
        raise ValueError("Unexpected Wi-Fi launchd cache identity")
    merged = plistlib.loads(cache.read_bytes())
    jobs = merged["LaunchDaemons"]
    for name in ("bluetoothd", "BlueTool"):
        job = jobs[f"/System/Library/LaunchDaemons/com.apple.{name}.plist"]
        if job.get("Disabled") or job["ProgramArguments"][0] != "/usr/sbin/" + name:
            raise ValueError(f"Unexpected stock job: {name}")
    overrides = report["launchd_job_overrides"]["com.apple.BlueTool"]
    if overrides != dict(UserName="root", EnableTransactions=True,
                         EnablePressuredExit=False, ThrottleInterval=3):
        raise ValueError("Unexpected BlueTool policy")
    jobs["/System/Library/LaunchDaemons/com.apple.BlueTool.plist"].update(overrides)
    cache.write_bytes(plistlib.dumps(merged, sort_keys=False))
    subprocess.run(["plutil", "-convert", "binary1", cache], check=True)
    if plistlib.loads(cache.read_bytes()) != merged:
        raise ValueError("Bluetooth launchd cache round-trip mismatch")
    sig.unlink()
    subprocess.run(["codesign", "--force", "--sign", "-", "--pagesize", "16384",
                    "--digest-algorithm", "sha256", "--identifier", "org.unixnu.zorn.launchd-cache",
                    "--detached", sig, cache], check=True)
    new = verified_cdhash(cache, sig)
    entries[:] = [entry for entry in entries if entry[0] not in (key, key + ".sig")]
    for name, path in ((key, cache), (key + ".sig", sig)):
        entries.append((name, 0o644, path.read_bytes()))
    meta["launchd_cache"].update(output_sha256=sha256_file(cache), cdhash=new,
        detached_signature_sha256=sha256_file(sig), job_overrides=report["launchd_job_overrides"])
    # Older Wi-Fi manifests used shortened firmware names. Record actual addon paths.
    meta["files"] = {name: hashlib.sha256(data).hexdigest() for name, _, data in entries}
    meta.update(launchd_cache_cdhash=new, bluetooth_cdhashes=hashes,
                bluetoothd_input_sha256=expected,
                cdhashes=sorted((set(meta["cdhashes"]) - {old}) | {new, *hashes.values()}))


def stage_bluetooth(base: Path, out: Path, directory: Path, unixnu: Path,
                    daemon: Path | None = None, qbt: Path | None = None) -> None:
    """Extend a finished Wi-Fi addon without regenerating its signed contents."""
    pins = {
        "hmtbtfw20.tlv": (266260, "1f4948c6656268edd2ac872b2c00e8197201f90b6f5153709bece5f63f1bace9"),
        "hmtnv20.bin": (9492, "d2efc2ea06d7b69a42255d5a9294840f58ea4c9aad8a7f8c07ca033f2e2f1975"),
    }
    if base == out or out.is_relative_to(REPO):
        raise SystemExit("Use a separate runtime output outside the device repository")
    meta = json.loads(base.with_suffix(".json").read_text())
    digest = sha256_file(base)
    if meta.get("out_addon_sha256") != digest or not meta.get("cdhashes"):
        raise SystemExit("Missing or stale Wi-Fi addon metadata")
    addon = runpy.run_path(str(unixnu / "scripts/addon-add-dir.py"))
    original = addon["read"](base)
    names = {"bluetooth/" + n for n in pins}
    entries = [entry for entry in original if entry[0] not in names]
    for name, (size, expected) in pins.items():
        data = (directory / name).read_bytes()
        if len(data) != size or hashlib.sha256(data).hexdigest() != expected:
            raise SystemExit(f"Wrong K80 firmware identity for {name}")
        entries.append(("bluetooth/" + name, 0o644, data))
        meta["files"]["bluetooth/" + name] = expected
    out.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=out.parent) as tmp:
        if daemon:
            stage_bt_userland(entries, meta, Path(tmp), daemon, qbt)
        candidate = Path(tmp) / out.name
        addon["write"](candidate, entries)
        if addon["read"](candidate) != entries:
            raise SystemExit("NGPUADD2 readback mismatch")
        meta.update(base_addon_sha256=digest, out_addon=out.name,
                    out_addon_bytes=candidate.stat().st_size, out_addon_sha256=sha256_file(candidate))
        candidate.replace(out)
    out.with_suffix(".json").write_text(json.dumps(meta, indent=2) + "\n")
    print(f"BT addon verified: {len(entries)} entries, {len(meta['cdhashes'])} CDHashes")


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--base-addon", required=True, type=Path)
    ap.add_argument("--out-addon", required=True, type=Path)
    mode = ap.add_mutually_exclusive_group(required=True)
    ap.add_argument("--bluetoothd", type=Path, help="External stock 24A446 daemon for Phase 16b")
    ap.add_argument("--qbt-dir", type=Path, help="External QcaBluetooth component checkout")
    mode.add_argument("--os-dmg", type=Path)
    mode.add_argument("--bt-fw-dir", type=Path, help="Append BT files to a finished Wi-Fi addon")
    ap.add_argument("--firmware-dir", type=Path, default=WORKSPACE / "out/zorn/wifi-fw-linux")
    ap.add_argument("--regdb", type=Path, default=WORKSPACE / "out/zorn-official-ios27/firmware/wifi/regdb.bin")
    ap.add_argument("--unixnu", type=Path, default=WORKSPACE / "UniXNU")
    ap.add_argument("--component", type=Path, default=REPO / "drivers/Ath12kWifi")
    ap.add_argument("--gpu-cdhash", default=DEFAULT_GPU_CDHASH)
    ap.add_argument("--pagesize", type=int, default=16384, choices=(4096, 16384))
    args = ap.parse_args()

    base_addon = args.base_addon.resolve()
    out_addon = args.out_addon.resolve()
    if bool(args.bluetoothd) != bool(args.qbt_dir) or (args.bluetoothd and not args.bt_fw_dir):
        ap.error("--bluetoothd and --qbt-dir require each other and --bt-fw-dir")
    if args.bt_fw_dir:
        stage_bluetooth(base_addon, out_addon, args.bt_fw_dir, args.unixnu.resolve(),
                        args.bluetoothd, args.qbt_dir)
        return 0
    os_dmg = args.os_dmg.resolve()
    fw_dir = args.firmware_dir.resolve()
    unixnu = args.unixnu.resolve()
    component = args.component.resolve()

    if not base_addon.is_file():
        raise SystemExit(f"Missing base addon: {base_addon}")
    if not os_dmg.is_file():
        raise SystemExit(f"Missing OS DMG: {os_dmg}")
    if not (component / "tools/build-supplicant.py").is_file():
        raise SystemExit(f"Missing Ath12kWifi at {component}")

    with tempfile.TemporaryDirectory(prefix="zorn-wifi27-") as tmp_s:
        tmp = Path(tmp_s)
        stage = tmp / "stage"
        for sub in ("wifi-bin", "etc/wifi", "daemons", "xpc", "firmware"):
            (stage / sub).mkdir(parents=True, exist_ok=True)

        # 1. Stage SHA-256-verified WCN7850 firmware.
        for name, (exp_bytes, exp_sha) in FIRMWARE_PINS.items():
            src = fw_dir / name
            if src.is_file():
                data = src.read_bytes()
            else:
                url = f"{FIRMWARE_REPO}/-/raw/{FIRMWARE_REV}/ath12k/WCN7850/hw2.0/{name}"
                print(f"downloading {url}...")
                req = urllib.request.Request(url, headers={"User-Agent": "UniXNU-zorn/1.0"})
                with urllib.request.urlopen(req, timeout=120) as resp:
                    data = resp.read()
            if len(data) != exp_bytes or hashlib.sha256(data).hexdigest() != exp_sha:
                raise SystemExit(f"WCN7850 firmware mismatch for {name}")
            (stage / "firmware" / name).write_bytes(data)
        if args.regdb and args.regdb.is_file():
            shutil.copy2(args.regdb, stage / "firmware/regdb.bin")

        # 2. Build and 16 KiB-sign arm64e iOS wpa_supplicant.
        if not (component / "out/wpa-src").is_dir():
            subprocess.run(["bash", str(component / "tools/fetch-sources.sh")], check=True)
        subprocess.run(
            [sys.executable, str(component / "tools/build-supplicant.py"), "--target", "ios"],
            check=True,
        )
        sup_bin = stage / "wifi-bin/unixnu-wpa_supplicant"
        shutil.copy2(component / "out/wpa-ios/bin/wpa_supplicant", sup_bin)
        sup_bin.chmod(0o755)
        ent = tmp / "entitlements.plist"
        ent.write_bytes(plistlib.dumps({"com.apple.private.security.no-container": True}))
        subprocess.run([
            "codesign", "--force", "--sign", "-", "--pagesize", str(args.pagesize),
            "--identifier", "org.unixnu.wifi.supplicant",
            "--entitlements", str(ent), str(sup_bin),
        ], check=True)
        sup_cdhash = verified_cdhash(sup_bin)

        (stage / "etc/wifi/wpa_supplicant.conf").write_text(
            "# Networks arrive from the native Wi-Fi control channel.\nap_scan=1\n"
        )
        job = {
            "Label": "org.unixnu.wifi.supplicant",
            "ProgramArguments": [
                "/usr/libexec/unixnu-wpa_supplicant",
                "-Dsheng", "-ien0", "-c/private/var/ngpu/etc/wifi/wpa_supplicant.conf", "-q", "-s",
            ],
            "RunAtLoad": True,
            "KeepAlive": True,
            "ThrottleInterval": 3,
            "UserName": "root",
            "Umask": 0o77,
            "ProcessType": "Interactive",
        }
        (stage / "daemons/org.unixnu.wifi.supplicant.plist").write_bytes(plistlib.dumps(job))

        # 3. Mount OS DMG read-only, merge launchd.plist, detached-sign with 16 KiB pages.
        mnt = tmp / "os-mnt"
        mnt.mkdir()
        subprocess.run(
            ["hdiutil", "attach", "-readonly", "-nobrowse", "-mountpoint", str(mnt), str(os_dmg)],
            check=True,
        )
        try:
            xpc_out = stage / "xpc/launchd.plist"
            cache_meta = merge_launchd_cache(
                mnt / "System/Library/xpc/launchd.plist",
                stage / "daemons",
                xpc_out,
            )
        finally:
            subprocess.run(["hdiutil", "detach", str(mnt)], check=True)

        xpc_sig = xpc_out.with_suffix(".plist.sig")
        subprocess.run([
            "codesign", "--force", "--sign", "-", "--pagesize", str(args.pagesize),
            "--digest-algorithm", "sha256",
            "--identifier", "org.unixnu.zorn.launchd-cache",
            "--detached", str(xpc_sig), str(xpc_out),
        ], check=True)
        cache_cdhash = verified_cdhash(xpc_out, xpc_sig)
        cache_meta["cdhash"] = cache_cdhash
        cache_meta["detached_signature_sha256"] = sha256_file(xpc_sig)

        # 4. Pack into NGPUADD2 using official UniXNU addon-add-dir.py.
        out_addon.parent.mkdir(parents=True, exist_ok=True)
        candidate = tmp / "gpu-addon-out.bin"
        subprocess.run([
            sys.executable, str(unixnu / "scripts/addon-add-dir.py"),
            str(base_addon), str(candidate),
            "wifi-bin", str(stage / "wifi-bin"),
            "etc/wifi", str(stage / "etc/wifi"),
            "daemons", str(stage / "daemons"),
            "xpc", str(stage / "xpc"),
            FIRMWARE_PREFIX, str(stage / "firmware"),
        ], check=True)
        shutil.copy2(candidate, out_addon)

        cdhashes = sorted({args.gpu_cdhash.lower(), sup_cdhash.lower(), cache_cdhash.lower()})
        files = {
            str(p.relative_to(stage)): sha256_file(p)
            for p in sorted(stage.rglob("*")) if p.is_file()
        }
        meta = {
            "base_addon_sha256": sha256_file(base_addon),
            "out_addon": str(out_addon),
            "out_addon_bytes": out_addon.stat().st_size,
            "out_addon_sha256": sha256_file(out_addon),
            "gpu_cdhash": args.gpu_cdhash.lower(),
            "supplicant_cdhash": sup_cdhash.lower(),
            "launchd_cache_cdhash": cache_cdhash.lower(),
            "cdhashes": cdhashes,
            "firmware_prefix": FIRMWARE_PREFIX,
            "launchd_cache": cache_meta,
            "files": files,
        }
        meta_path = out_addon.with_suffix(".json")
        meta_path.write_text(json.dumps(meta, indent=2) + "\n")
        print(f"WIFI ADDON PASS: {out_addon} ({meta['out_addon_bytes']} B, {len(cdhashes)} CDHashes)")
        print(f"  meta: {meta_path}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
