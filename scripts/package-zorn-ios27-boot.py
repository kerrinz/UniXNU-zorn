#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause-Patent
"""Package a RAM-only, pre-DXE-watchdog-protected iOS 27.0.1 (24A446 / v57ap) boot.img.

Assembles kernel.macho (sealed with boot-args and verified __fips_hmacs),
ADT (with /chosen/kernel-ctrr-to-be-enabled=0), 3-module TrustCache
(OS + SystemOS + NativeAdrenoMetal), GpuAddon, RootPolicies, Data seed,
and 192 MiB FAT32 payload.img via official UniXNU tools and uefi-zorn.
"""
from __future__ import annotations

import argparse
import hashlib
import hmac
import json
import os
import runpy
from pathlib import Path
import shutil
import struct
import subprocess
import sys
import zipfile

REPO = Path(__file__).resolve().parents[1]
WORKSPACE = REPO.parent
DEFAULT_BUILD_ROOT = WORKSPACE / "out/zorn-official-ios27"
DEFAULT_OS_PROFILE = "ios-27.0.1-24A446-v57ap"
DEFAULT_GPU_CDHASH = "91ede4aba7a866b4b32b04d90a35d2e3de281d1d"
IPSW_URL = "https://updates.cdn-apple.com/2026FallFCS/052dd27b-a831-4746-b00a-2e6a7f5a5586/iPhone18,3_27.0.1_24A446_Restore.ipsw"
TRUST_PINS = {
    "043-70219-666.dmg.aea.trustcache": "92f465a48f4d4a6988bc984ffeb44f55c9f8233cb4292230ded002787fb7b88b",
    "043-69319-711.dmg.aea.trustcache": "1bb552ef361fb5f0613da65a9a069cfbd19b61edd59b26a18f2a6d6c3897e0e4",
}


def sha256_file(path: Path) -> str:
    with path.open("rb") as f:
        return hashlib.file_digest(f, "sha256").hexdigest()


def auto_find(candidates: list[Path], label: str) -> Path:
    for c in candidates:
        if c.is_file():
            return c.resolve()
    raise FileNotFoundError(f"Could not locate {label}; tried: {[str(c) for c in candidates]}")


def ensure_trustcaches(unixnu: Path, ipsw_dir: Path) -> None:
    ipsw_dir.mkdir(parents=True, exist_ok=True)
    missing = [name for name in TRUST_PINS if not (ipsw_dir / name).is_file()]
    if missing:
        sys.path.insert(0, str(unixnu / "scripts"))
        from unixnu import ipsw
        with ipsw.RangeFile(IPSW_URL) as rf, zipfile.ZipFile(rf) as zf:
            for name in missing:
                member = f"Firmware/{name}"
                print(f"fetching {member} from remote IPSW...")
                (ipsw_dir / name).write_bytes(zf.read(member))
    for name, expected in TRUST_PINS.items():
        got = sha256_file(ipsw_dir / name)
        if got != expected:
            raise ValueError(f"trustcache sha256 mismatch for {name}: {got} != {expected}")
    print("trustcaches verified:", list(TRUST_PINS.keys()))


def parse_adt(buf: bytes, off: int = 0) -> tuple[tuple[list[tuple[str, bytes]], list], int]:
    nprops, nchildren = struct.unpack_from("<II", buf, off)
    off += 8
    props = []
    for _ in range(nprops):
        name = buf[off:off + 32].split(b"\0")[0].decode("ascii")
        vlen = struct.unpack_from("<I", buf, off + 32)[0] & 0x7fffffff
        off += 36
        val = buf[off:off + vlen]
        off += (vlen + 3) & ~3
        props.append((name, val))
    children = []
    for _ in range(nchildren):
        ch, off = parse_adt(buf, off)
        children.append(ch)
    return (props, children), off


def serialize_adt(tree: tuple[list[tuple[str, bytes]], list]) -> bytes:
    props, children = tree
    out = bytearray(struct.pack("<II", len(props), len(children)))
    for name, val in props:
        nb = name.encode("ascii")
        if len(nb) > 31:
            raise ValueError(f"ADT property name too long: {name!r}")
        out += nb.ljust(32, b"\0")
        out += struct.pack("<I", len(val))
        out += val
        pad = (-len(val)) & 3
        if pad:
            out += b"\0" * pad
    for ch in children:
        out += serialize_adt(ch)
    return bytes(out)


def derive_wifi_mac(ecid_hex: str) -> bytes:
    seed = int(ecid_hex, 16)
    h = 0xcbf29ce484222325
    mask = (1 << 64) - 1
    for i in range(8):
        h = ((h ^ ((seed >> (8 * i)) & 0xff)) * 0x100000001b3) & mask
    mac = bytearray((h >> (8 * i)) & 0xff for i in range(6))
    mac[0] = (mac[0] & 0xfe) | 0x02
    return bytes(mac)


def derive_bt_mac(ecid: str) -> bytes:
    seed = int(ecid, 16).to_bytes(8, "little")
    mac = bytearray(hashlib.sha256(b"unixnu-bluetooth" + seed).digest()[:6])
    mac[0] = (mac[0] & 0xfc) | 2
    return bytes(mac)


def bt_properties(mac: bytes) -> dict[str, bytes]:
    return {"name": b"bluetooth\0", "device_type": b"bluetooth\0",
            "compatible": b"qcom,wcn7850-bt\0", "local-mac-address": mac,
            "transport-encoding": struct.pack("<I", 1), "transport-speed": struct.pack("<I", 3200000),
            "transport": struct.pack("<I", 1), "speed": struct.pack("<I", 3200000)}


def configure_bluetooth(tree, mac: bytes | None) -> None:
    for props, children in tree[1]:
        name = dict(props).get("name", b"").rstrip(b"\0")
        if name == b"chosen":
            props[:] = [pair for pair in props if pair[0] != "mac-address-bluetooth0"]
            if mac:
                props.append(("mac-address-bluetooth0", mac))
        elif name == b"arm-io":
            nodes = [n for n in children if dict(n[0]).get("name", b"").rstrip(b"\0") == b"bluetooth"]
            children[:] = [n for n in children if n not in nodes]
            if mac:
                attrs, sub = nodes[0] if nodes else ([], [])
                children.append((list((dict(attrs) | bt_properties(mac)).items()), sub))


def readback_fat_member(fat: Path, member: str) -> str:
    cmd = ["mcopy", "-i", str(fat), f"::/{member}", "-"]
    with subprocess.Popen(cmd, stdout=subprocess.PIPE) as proc:
        digest = hashlib.file_digest(proc.stdout, "sha256").hexdigest()
        if proc.wait():
            raise subprocess.CalledProcessError(proc.returncode, cmd)
    return digest


def verify_fips_hmac(kernel_path: Path) -> dict:
    data = kernel_path.read_bytes()
    offset = 32
    header = 0
    for _ in range(struct.unpack_from("<I", data, 16)[0]):
        cmd, length = struct.unpack_from("<II", data, offset)
        if cmd == 0x80000035:
            name = struct.unpack_from("<I", data, offset + 24)[0]
            if data[offset + name:data.index(b"\0", offset + name)] == b"com.apple.kernel":
                header = struct.unpack_from("<Q", data, offset + 16)[0]
        offset += length
    if header == 0:
        raise ValueError("com.apple.kernel entry not found in MH_FILESET")
    offset = header + 32
    code = integrity = None
    for _ in range(struct.unpack_from("<I", data, header + 16)[0]):
        cmd, length = struct.unpack_from("<II", data, offset)
        if cmd == 0x19:
            for i in range(struct.unpack_from("<I", data, offset + 64)[0]):
                sec = offset + 72 + i * 80
                sn, sgn, addr, sz, pos = struct.unpack_from("<16s16sQQI", data, sec)
                sn, sgn = sn.rstrip(b"\0"), sgn.rstrip(b"\0")
                if sn == b"__text" and sgn in (b"__TEXT", b"__TEXT_EXEC") and code is None:
                    code = (pos, sz, addr)
                if sn == b"__fips_hmacs":
                    if integrity is not None or sz != 32:
                        raise ValueError("unexpected __fips_hmacs section")
                    integrity = pos
        offset += length
    if code is None or integrity is None:
        raise ValueError("missing __text or __fips_hmacs")
    stored = data[integrity:integrity + 32]
    computed = hmac.digest(b"\0", data[code[0]:code[0] + code[1]], "sha256")
    if stored != computed:
        raise ValueError(f"__fips_hmacs mismatch: stored={stored.hex()} computed={computed.hex()}")
    return {
        "header_offset": hex(header),
        "code_file_offset": hex(code[0]),
        "code_bytes": code[1],
        "hmac_file_offset": hex(integrity),
        "hmac_sha256": stored.hex(),
    }


def detect_gpu_cdhash(gpu_addon: Path, explicit: str | None) -> str:
    if explicit:
        if len(explicit) != 40:
            raise ValueError(f"--gpu-cdhash must be 40 hex chars, got {explicit!r}")
        return explicit.lower()
    manifest_candidates = [
        gpu_addon.parent / "gpu-addon-manifest.json",
        gpu_addon.parent.parent / "native-metal-ios27/manifest.json",
    ]
    for mc in manifest_candidates:
        if mc.is_file():
            data = json.loads(mc.read_text())
            cdhash = data.get("cdhash") or data.get("plugin_cdhash")
            if isinstance(cdhash, str) and len(cdhash) == 40:
                return cdhash.lower()
    return DEFAULT_GPU_CDHASH


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--out", required=True, type=Path, help="Output directory for packed boot.img")
    ap.add_argument("--tag", default=None, help="Boot menu entry id/title suffix")
    ap.add_argument("--build-root", type=Path, default=DEFAULT_BUILD_ROOT)
    ap.add_argument("--unixnu", type=Path, default=WORKSPACE / "UniXNU")
    ap.add_argument("--uefi", type=Path, default=WORKSPACE / "uefi-zorn")
    ap.add_argument("--kernel", type=Path, default=None)
    ap.add_argument("--uefi-fd", type=Path, default=None)
    ap.add_argument("--gpu-addon", type=Path, default=None)
    ap.add_argument("--gpu-cdhash", default=None)
    ap.add_argument("--extra-cdhash", action="append", default=[],
                    help="Additional 40-hex-digit owner CDHash to append to TrustCache module 3 (repeatable)")
    ap.add_argument("--data-dbr", type=Path, default=None)
    ap.add_argument("--ecid", default="0000000000000001", help="16-hex-digit unique-chip-id")
    ap.add_argument("--dpu-scanout", type=int, default=2)
    ap.add_argument("--zorn-bl", type=int, default=1)
    ap.add_argument("--vsync", type=int, default=60)
    ap.add_argument("--zorn-usb", type=int, choices=(1, 2), default=1,
                    help="USB0 owner (1 CDC console, 2 native AppleUSBXDCI)")
    ap.add_argument("--wdt-hold", type=int, default=240,
                    help="Timed watchdog hold in seconds (0 disables it; >0 enables it)")
    ap.add_argument("--pre-dxe-watchdog", action=argparse.BooleanOptionalAction, default=None,
                    help="Override pre-DXE Recovery watchdog selection (default follows --wdt-hold)")
    ap.add_argument("--vmm-hide", default="",
                    help="Comma-separated process names hidden from kern.hv_vmm_present (empty/none disables)")
    ap.add_argument("--data-persist", type=int, default=2,
                    help="Persistent Data store mode (0=off, 1=ro, 2=rw)")
    ap.add_argument("--owner-staged-apps", type=int, default=1,
                    help="Bindfs union OS /private/var/staged_system_apps over /Applications (0=off, 1=on)")
    ap.add_argument("--boot-payload-release", type=int, default=0,
                    help="Release PackedRAMDisk pages to VM after import (0=off, 1=on)")
    ap.add_argument("--bt", type=int, choices=(0, 1), default=0,
                    help="Enable WCN7850 Bluetooth (0=off, 1=on)")
    ap.add_argument("--wifi", type=int, default=1,
                    help="Enable WCN7850 Wi-Fi (0=off, 1=on)")
    ap.add_argument("--audio", type=int, default=1,
                    help="Enable pure-kernel NativeIOA2Audio (0=off, 1=on)")
    ap.add_argument("--sensors", type=int, choices=(0, 1), default=1,
                    help="Enable ADSP SEE sensor discovery and IMU streaming (default: 1)")
    ap.add_argument("--battery", type=int, choices=(0, 1), default=1,
                    help="Enable PMIC GLINK battery reporting (default: 1)")
    ap.add_argument("--baseband", type=int, default=0,
                    help="Enable K80 MPSS + QcomBaseband + CommCenter (0=off, 1=on)")
    ap.add_argument("--extra-boot-args", default="")
    args = ap.parse_args()

    out = args.out.resolve()
    tag = args.tag or out.name
    build_root = args.build_root.resolve()
    unixnu = args.unixnu.resolve()
    uefi = args.uefi.resolve()
    work = build_root / "zorn" / DEFAULT_OS_PROFILE / "zorn_ios27"
    ipsw_dir = build_root / "ipsw/24A446"

    kernel_src = (args.kernel or (work / "kernel/kernel.macho")).resolve()
    dtb = (build_root / "runtime/zorn-hardware-ios27.dtb").resolve()
    gpu_addon = (args.gpu_addon.resolve() if args.gpu_addon else auto_find([
        build_root / "runtime/gpu-addon-ios27-m16.bin",
        build_root / "runtime/gpu-addon-ios27-m13.bin",
        build_root / "runtime/gpu-addon-ios27.bin",
    ], "gpu-addon"))
    vroot_src = (work / "tree/build/zorn-storage27/root-policies.bin").resolve()
    data_dbr = (args.data_dbr.resolve() if args.data_dbr else auto_find([
        build_root / "runtime/data-8g-nodim.dbr",
        build_root / "runtime/data-1g-nodim.dbr",
    ], "data-dbr"))
    unixnu_efi = (build_root / "runtime/efi/UniXNU.efi").resolve()
    darwinboot_efi = (build_root / "runtime/efi/DarwinBoot.efi").resolve()
    fd_path = (args.uefi_fd.resolve() if args.uefi_fd else auto_find([
        WORKSPACE / "out/zorn-ios26-from-scratch/uefi/SILICIUM_UEFI.fd",
        WORKSPACE / "out/zorn/mpss-fd415/Build/zorn26Platform/DEBUG_CLANGPDB/FV/SILICIUM_UEFI.fd",
        uefi / "Build/zorn26Platform/DEBUG_CLANGPDB/FV/SILICIUM_UEFI.fd",
    ], "SILICIUM_UEFI.fd"))

    for req in (kernel_src, dtb, gpu_addon, vroot_src, data_dbr, unixnu_efi, darwinboot_efi, fd_path):
        if not req.is_file():
            raise FileNotFoundError(f"Required input missing: {req}")

    if len(args.ecid) != 16:
        raise ValueError(f"--ecid must be 16 hex digits, got {args.ecid!r}")
    int(args.ecid, 16)

    if args.wdt_hold < 0:
        raise ValueError("--wdt-hold must be >= 0")
    if args.bt:
        read_addon = runpy.run_path(str(unixnu / "scripts/addon-add-dir.py"))["read"]
        files = {name: len(data) for name, _, data in read_addon(gpu_addon)}
        for name, size in (("bluetooth/hmtbtfw20.tlv", 266260), ("bluetooth/hmtnv20.bin", 9492)):
            if files.get(name) != size:
                raise ValueError(f"{gpu_addon.name} lacks valid {name}. Stage with --bt-fw-dir first.")
    ensure_trustcaches(unixnu, ipsw_dir)
    gpu_cdhash = detect_gpu_cdhash(gpu_addon, args.gpu_cdhash)
    owner_cdhashes = {gpu_cdhash}
    addon_meta = gpu_addon.with_suffix(".json")
    if addon_meta.is_file():
        meta = json.loads(addon_meta.read_text())
        for h in meta.get("cdhashes", []):
            if isinstance(h, str) and len(h) == 40:
                owner_cdhashes.add(h.lower())
    for h in args.extra_cdhash:
        h = h.strip().lower()
        if len(h) != 40:
            raise ValueError(f"--extra-cdhash must be 40 hex chars, got {h!r}")
        owner_cdhashes.add(h)
    sorted_cdhashes = sorted(owner_cdhashes)

    fb_bgra_fixup = args.dpu_scanout >= 2
    text_fixups = [
        # V57AP (iPhone 17) QuartzCore -[CASecureIndicatorLayer _copyRenderLayer:layerFlags:commitFlags:]
        "dyld_shared_cache_arm64e.01,416f058,21020054,11000014",
    ]
    if fb_bgra_fixup:
        # 8-bit BGRA direct DPU scanout
        text_fixups.append("dyld_shared_cache_arm64e.01,4061928,08060037,1f2003d5")
    text_fixups.extend([
        # V57AP (24A446) UIKitCore -[UIKeyboardInputModeController isDictationLanguageEnabled:]
        # Break keyboard dictation notification infinite loop / 100% CPU spike.
        "dyld_shared_cache_arm64e.01,4c8e65c,17010037,08000014",
        # V57AP (24A446) UIKitCore -[UIDictationController init]
        "dyld_shared_cache_arm64e.01,4702038,c0120034,96000014",
        # V57AP (24A446) UIKitCore -[UIDictationController postNotificationName:userInfo:]
        "dyld_shared_cache_arm64e.01,4c191dc,40030037,00130037",
        # V57AP (24A446) dasd -[_APRSMLFreezerRecommendation loadModel]: nil-guard crash loop
        "dasd,b7748,400200b4,c00c00b4",
    ])

    boot_args = (
        "-v serial=3 debug=0x14e "
        "offline-mobile-graphics-load=1 offline-legacy-register=1 "
        "offline-legacy-gop=1 offline-legacy-pm=1 offline-legacy-validate=1 "
        "offline-legacy-transfer=1 offline-legacy-cpu-present=1 offline-legacy-phase=4 "
        f"offline-legacy-unit-scale=3 vsync={args.vsync} "
        f"dpu-scanout={args.dpu_scanout} zorn-bl={args.zorn_bl} backlight-control=1 "
        f"zorn_usb={args.zorn_usb} zorn_wdt_hold={args.wdt_hold} gpu-power=9 gpu-metal=1 gpu-addon=1 gpu-dcvs=1 "
        "smp=1 armcpu-self-ipi=1 cpus=8 pmgr=2 vm_compressor=2 "
        "sched_preemption_disable_debug_mode=0 interrupt-masked-debug-mode=0 "
        "offline-key-events=1 aks=1 aks-sls=3 offline-hid-input=1 zorn-buttons=1 zorn-touch=1 "
        "native-source-storage=1 owner-dataprotect=1 -apfs_shared_datavolume no-lc=1 "
        "disable-watchdogd=1 lite=1 kt_fixed_zones=120 -no_slto_panic -no_vnode_jetsam "
        "use_contiguous_hint=0"
    )
    if args.data_persist > 0:
        boot_args = f"{boot_args} data-persist={args.data_persist}"
    if args.owner_staged_apps > 0:
        boot_args = f"{boot_args} owner-staged-apps={args.owner_staged_apps}"
    if args.boot_payload_release > 0:
        boot_args = f"{boot_args} boot-payload-release={args.boot_payload_release}"
    if args.wifi > 0:
        boot_args = f"{boot_args} wifi={args.wifi}"
    if args.bt > 0:
        boot_args = f"{boot_args} bt={args.bt}"
    if args.audio > 0:
        boot_args = f"{boot_args} audio={args.audio}"
    boot_args = f"{boot_args} sensors={args.sensors}"
    if args.battery == 1:
        boot_args = f"{boot_args} battery=1"
    if args.baseband > 0:
        boot_args = f"{boot_args} zorn_mpss_boot=1 zmro=2 zm32=1 coachz-baseband=1"
        if args.wdt_hold > 0:
            zmstop = max(30, args.wdt_hold - 15)
            boot_args = f"{boot_args} zmstop={zmstop}"
    vmm_hide = args.vmm_hide.strip()
    if (args.audio == 1 or args.baseband == 1) and not vmm_hide:
        vmm_hide = "1"
    if vmm_hide and vmm_hide.lower() != "none":
        boot_args = f"{boot_args} vmm-hide={vmm_hide}"
    if args.extra_boot_args.strip():
        boot_args = f"{boot_args} {args.extra_boot_args.strip()}"
    if len(boot_args) >= 1000:
        raise ValueError(f"boot_args too long ({len(boot_args)} >= 1000 bytes): {boot_args}")
    print(f"boot_args length: {len(boot_args)} bytes")

    if out.exists():
        shutil.rmtree(out)
    out.mkdir(parents=True)

    kernel = out / "kernel.macho"
    shutil.copyfile(kernel_src, kernel)

    seal_env = dict(os.environ, UNIXNU_XNU_ARCH="arm64e", UNIXNU_IOS_VERSION="27.0")
    seal = subprocess.run(
        [
            sys.executable, str(unixnu / "scripts/seal-source-crypto-kernel.py"),
            str(kernel), "--kernel-args", boot_args,
        ],
        cwd=work / "tree",
        env=seal_env,
        capture_output=True,
        text=True,
        check=True,
    )
    print("seal:", seal.stdout.strip())
    hmac_info = verify_fips_hmac(kernel)
    print("hmac_verified:", json.dumps(hmac_info))

    sys.path.insert(0, str(unixnu / "scripts"))
    from unixnu import devicetree
    status_json = subprocess.check_output([
        sys.executable, str(unixnu / "unixnu"), "status",
        "-D", str(REPO), "--os", DEFAULT_OS_PROFILE,
        "--out", str(build_root), "--json",
    ], text=True)
    board = json.loads(status_json)["board"]
    board.setdefault("payload", {})["text_fixups"] = text_fixups
    board.setdefault("payload", {}).setdefault("adt", {})["packed_data_ramdisk"] = True
    adt_bytes = devicetree.generate(
        dtb, board, unique_chip_id=args.ecid.lower(),
        data=True, trust=True, addon=True, root_policies=True,
    )
    wifi_mac = derive_wifi_mac(args.ecid.lower()) if args.wifi > 0 else None
    bt_mac = derive_bt_mac(args.ecid) if args.bt > 0 else None
    add_baseband = args.baseband > 0
    adt_tree, adt_end = parse_adt(adt_bytes)
    if adt_end != len(adt_bytes):
        raise ValueError(f"ADT pre-patch parse mismatch: {adt_end} vs {len(adt_bytes)}")
    configure_bluetooth(adt_tree, bt_mac)
    has_baseband = False
    for props, children in adt_tree[1]:
        pm = dict(props)
        node_name = pm.get("name", b"").rstrip(b"\0")
        if node_name == b"chosen":
            if wifi_mac is not None and "mac-address-wifi0" not in pm:
                props.append(("mac-address-wifi0", wifi_mac))
            if add_baseband and "coachz-baseband" not in pm:
                props.append(("coachz-baseband", struct.pack("<I", 1)))
        elif node_name == b"baseband":
            has_baseband = True
        elif node_name == b"product":
            if add_baseband and "baseband-chipset" not in pm:
                props.append(("baseband-chipset", b"mav25\0"))
            # SPU/CoreMotion discovery expects the two product sensor endpoints.
            child_names = {dict(cp).get("name", b"").rstrip(b"\0") for cp, _ in children}
            for sensor_name, usage in ((b"accel", 3), (b"gyro", 9)):
                if sensor_name not in child_names:
                    children.append(([('name', sensor_name + b"\0"),
                                      ('device_type', sensor_name + b"\0"),
                                      ('device-usage-page', struct.pack('<I', 0xff00)),
                                      ('device-usage', struct.pack('<I', usage))], []))
        elif node_name == b"arm-io" and wifi_mac is not None:
            wlan_node = None
            for cprops, cchildren in children:
                if dict(cprops).get("name", b"").rstrip(b"\0") == b"wlan":
                    wlan_node = (cprops, cchildren)
                    break
            if wlan_node is None:
                children.append((
                    [
                        ("name", b"wlan\0"),
                        ("compatible", b"qcom,wcn7850\0"),
                        ("local-mac-address", wifi_mac),
                    ],
                    [],
                ))
            elif "local-mac-address" not in dict(wlan_node[0]):
                wlan_node[0].append(("local-mac-address", wifi_mac))
    if add_baseband and not has_baseband:
        adt_tree[1].append((
            [
                ("name", b"baseband\0"),
                ("compatible", b"baseband,n41\0"),
                ("device_type", b"baseband\0"),
                ("model", b"mav25\0"),
                ("baseband-chipset", b"mav25\0"),
                ("transport", b"pcie\0"),
                ("chip-id", struct.pack("<I", 0x001F30E1)),
                ("baseband-chip-id", struct.pack("<I", 0x001F30E1)),
                ("class", struct.pack("<I", 3)),
                ("imeisv", struct.pack("<I", 13)),
                ("default-options", struct.pack("<I", 4)),
                ("num-sim-slots", struct.pack("<I", 2)),
                ("device-imei", bytes(32)),
                ("region-sku", bytes(64)),
            ],
            [],
        ))
    adt_bytes = serialize_adt(adt_tree)
    rt_tree, rt_end = parse_adt(adt_bytes)
    if rt_end != len(adt_bytes) or not adt_bytes:
        raise ValueError(f"ADT round-trip mismatch: {rt_end} vs {len(adt_bytes)}")
    root_props = dict(rt_tree[0])
    if root_props.get("model", b"").rstrip(b"\0") != b"iPhone18,3":
        raise ValueError(f"unexpected model: {root_props.get('model')!r}")
    ctrr_found = None
    gamut_found = None
    chosen_bt_mac = bt_node = None
    chosen_wifi_mac = None
    wlan_local_mac = None
    fixups_blob = None
    chosen_bb = None
    bb_node_found = False
    product_bb_chipset = None
    for props, children in rt_tree[1]:
        pm = dict(props)
        node_name = pm.get("name", b"").rstrip(b"\0")
        if node_name == b"chosen":
            ctrr_found = pm.get("kernel-ctrr-to-be-enabled")
            chosen_bt_mac = pm.get("mac-address-bluetooth0")
            chosen_wifi_mac = pm.get("mac-address-wifi0")
            fixups_blob = pm.get("text-fixups")
            chosen_bb = pm.get("coachz-baseband")
        elif node_name == b"baseband":
            bb_node_found = True
        elif node_name == b"product":
            if "artwork-display-gamut" in pm:
                gamut_found = pm["artwork-display-gamut"].rstrip(b"\0").decode("ascii", errors="replace")
            product_bb_chipset = pm.get("baseband-chipset")
        elif node_name == b"arm-io":
            for cprops, _ in children:
                cpm = dict(cprops)
                if cpm.get("name", b"").rstrip(b"\0") == b"bluetooth":
                    bt_node = cpm
                if cpm.get("name", b"").rstrip(b"\0") == b"wlan":
                    wlan_local_mac = cpm.get("local-mac-address")
    if chosen_bt_mac != bt_mac or (bt_mac and (not bt_node or any(
            bt_node.get(k) != v for k, v in bt_properties(bt_mac).items()))):
        raise ValueError("Bluetooth ADT round-trip mismatch")
    if ctrr_found != struct.pack("<I", 0):
        raise ValueError(f"/chosen/kernel-ctrr-to-be-enabled missing or wrong: {ctrr_found!r}")
    expected_fixups = b"".join(x.encode("ascii") + b"\0" for x in text_fixups)
    if fixups_blob != expected_fixups:
        raise ValueError(f"/chosen/text-fixups mismatch: {fixups_blob!r} != {expected_fixups!r}")
    if wifi_mac is not None:
        if chosen_wifi_mac != wifi_mac:
            raise ValueError(f"/chosen/mac-address-wifi0 missing or wrong: {chosen_wifi_mac!r}")
        if wlan_local_mac != wifi_mac:
            raise ValueError(f"/arm-io/wlan/local-mac-address missing or wrong: {wlan_local_mac!r}")
    if add_baseband:
        if chosen_bb != struct.pack("<I", 1):
            raise ValueError(f"/chosen/coachz-baseband missing or wrong: {chosen_bb!r}")
        if not bb_node_found:
            raise ValueError("/baseband ADT node missing")
        if product_bb_chipset != b"mav25\0":
            raise ValueError(f"/product/baseband-chipset missing or wrong: {product_bb_chipset!r}")
    adt = out / "kernel.macho.adt"
    adt.write_bytes(adt_bytes)
    mac_desc = f", wifi_mac={wifi_mac.hex(':')}" if wifi_mac is not None else ""
    bb_desc = ", baseband=mav25" if add_baseband else ""
    print(f"ADT: {len(adt_bytes)} bytes, model=iPhone18,3, ecid={args.ecid.lower()}, ctrr=0, gamut={gamut_found}, fixups={len(text_fixups)}{mac_desc}{bb_desc}, sha256={sha256_file(adt)}")

    tc_base = out / "ipsw-trust.bundle"
    tc = out / "kernel.macho.trustcache"
    subprocess.run([
        sys.executable, str(unixnu / "scripts/bundle-ipsw-trust.py"),
        str(tc_base),
        str(ipsw_dir / "043-70219-666.dmg.aea.trustcache"),
        str(ipsw_dir / "043-69319-711.dmg.aea.trustcache"),
    ], check=True)
    subprocess.run([
        sys.executable, str(unixnu / "scripts/trust-append-module.py"),
        str(tc_base), str(tc), *sorted_cdhashes,
    ], check=True)

    menu = out / "unixnu.toml"
    menu.write_text(
        'version = 1\n'
        '[boot]\n'
        'timeout = 0\n'
        f'default = "{tag}"\n'
        'connect_all = false\n'
        'on_return = "reset"\n'
        'return_timeout = 1\n'
        '[kits]\n'
        'autoload = false\n'
        '[[driver]]\n'
        'path = "Drivers/DarwinBoot.efi"\n'
        'connect = false\n'
        '[[entry]]\n'
        f'id = "{tag}"\n'
        f'title = "K80 iOS 27.0.1 (24A446 v57ap) {tag}"\n'
        'type = "xnu"\n'
        'path = "Payloads/kernel.macho"\n'
        'initrd = "Payloads/scratch-data.img"\n'
        f'args = "{boot_args}"\n'
    )

    fat = out / "payload.img"
    env = dict(os.environ, MTOOLS_SKIP_CHECK="1", TZ="UTC")
    subprocess.run([
        "mformat", "-C", "-F", "-c", "1", "-T", "393216",
        "-v", "ZORNESP", "-N", "53484e47", "-i", str(fat), "::",
    ], env=env, check=True)
    for d in ("EFI", "EFI/BOOT", "EFI/UniXNU", "EFI/UniXNU/Drivers", "EFI/UniXNU/Payloads"):
        subprocess.run(["mmd", "-i", str(fat), f"::/{d}"], env=env, check=True)

    members = [
        ("EFI/BOOT/BOOTAA64.EFI", unixnu_efi),
        ("EFI/UniXNU/Drivers/DarwinBoot.efi", darwinboot_efi),
        ("EFI/UniXNU/unixnu.toml", menu),
        ("EFI/UniXNU/Payloads/kernel.macho", kernel),
        ("EFI/UniXNU/Payloads/kernel.macho.adt", adt),
        ("EFI/UniXNU/Payloads/kernel.macho.trustcache", tc),
        ("EFI/UniXNU/Payloads/kernel.macho.gpuaddon", gpu_addon),
        ("EFI/UniXNU/Payloads/kernel.macho.vroot", vroot_src),
        ("EFI/UniXNU/Payloads/scratch-data.img", data_dbr),
    ]
    for fat_path, src in members:
        subprocess.run(["mcopy", "-i", str(fat), str(src), f"::/{fat_path}"], env=env, check=True)
    verified = {}
    for fat_path, src in members:
        h = sha256_file(src)
        got = readback_fat_member(fat, fat_path)
        if got != h:
            raise ValueError(f"FAT readback mismatch for {fat_path}: {got} != {h}")
        verified[fat_path] = {"bytes": src.stat().st_size, "sha256": h}
    print("FAT readback verified:", list(verified.keys()))

    markers = struct.pack("<8sII8sII", b"ZORNGHWD", 1, 0xfffffffe, b"ZORNTPWR", 1, 0xfffffffe)
    with fat.open("r+b") as vol:
        hdr = vol.read(512)
        sector_size, _, reserved = struct.unpack_from("<HBH", hdr, 0x0b)
        backup, = struct.unpack_from("<H", hdr, 0x32)
        if not (sector_size == 512 and hdr[-2:] == b"\x55\xaa" and 0 < backup < reserved):
            raise ValueError("unexpected FAT32 boot sector")
        for off in (0, backup * sector_size):
            vol.seek(off + 0x180)
            vol.write(markers)
            vol.seek(off + 0x1be)
            vol.write(bytes(64))

    boot = out / "boot.img"
    subprocess.run([
        sys.executable, "-B", str(uefi / "scripts/package-zorn-boot.py"),
        "--fd", str(fd_path), "--ramdisk", str(fat),
        *( ["--pre-dxe-watchdog"] if (args.pre_dxe_watchdog if args.pre_dxe_watchdog is not None else args.wdt_hold > 0) else []),
        "--output", str(boot),
    ], check=True)

    manifest = {
        "os_profile": DEFAULT_OS_PROFILE,
        "product": "iPhone18,3",
        "tag": tag,
        "boot_args": boot_args,
        "ecid": args.ecid.lower(),
        "ctrr_to_be_enabled": 0,
        "artwork_display_gamut": gamut_found,
        "dpu_scanout": args.dpu_scanout,
        "zorn_bl": args.zorn_bl,
        "vsync": args.vsync,
        "zorn_usb": args.zorn_usb,
        "wdt_hold": args.wdt_hold,
        "data_persist": args.data_persist,
        "owner_staged_apps": args.owner_staged_apps,
        "boot_payload_release": args.boot_payload_release,
        "wifi": args.wifi,
        "bt": args.bt,
        "audio": args.audio,
        "sensors": args.sensors,
        "battery": args.battery,
        "baseband": args.baseband,
        "data_dbr": str(data_dbr),
        "gpu_addon": str(gpu_addon),
        "vmm_hide": vmm_hide if (vmm_hide and vmm_hide.lower() != "none") else None,
        "fb_bgra_fixup": fb_bgra_fixup,
        "gpu_cdhash": gpu_cdhash,
        "owner_cdhashes": sorted_cdhashes,
        "pre_dxe_watchdog": True,
        "ram_only": True,
        "kernel_src_sha256": sha256_file(kernel_src),
        "uefi_fd_sha256": sha256_file(fd_path),
        "hmac": hmac_info,
        "boot_img": {
            "path": str(boot),
            "bytes": boot.stat().st_size,
            "sha256": sha256_file(boot),
        },
        "verified_members": verified,
    }
    (out / "package-manifest.json").write_text(json.dumps(manifest, indent=2) + "\n")
    print(f"PACKAGE PASS: {boot} ({boot.stat().st_size} B, sha256={manifest['boot_img']['sha256']})")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
