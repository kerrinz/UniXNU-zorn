#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause-Patent
"""Build K80 WCN7850 Wi-Fi archive libZornWifi27.a for iOS 27 (arm64e, 16 KiB pages).

Reuses UniXNU-zorn/drivers/Ath12kWifi (compiled freestanding with _nwk symbol
prefix renaming matching UniXNU's build-ath12k-wifi.py), K80 SM8650 PCIe0/PHY/RPMh/SMMU
helpers in native/wifi/, native/input/, native/ufs-read/, and native/wifi27/.
"""
import concurrent.futures
import hashlib
import json
import os
from pathlib import Path
import shlex
import shutil
import subprocess
import sys

from zorn_xnu_compile import compile_from_record, load_recipe

ROOT = Path.cwd()
DEVICE = Path(os.environ.get("UNIXNU_DEVICE") or json.loads((ROOT.parents[1] / "state.json").read_text())["device"]).resolve()
WIFI27 = DEVICE / "native/wifi27"
WIFI_COMMON = DEVICE / "native/wifi"
ATH12K = DEVICE / "drivers/Ath12kWifi"
OUT = ROOT / "build/zorn-wifi27"
OUT.mkdir(parents=True, exist_ok=True)

sys.path.insert(0, str(ROOT / "scripts"))
from kernel_target import ARCH, IOS_VERSION, TRIPLE

if ARCH != "arm64e" or not IOS_VERSION.startswith("27."):
    raise SystemExit(f"build-zorn-wifi27.py requires arm64e iOS 27, got {ARCH} {IOS_VERSION}")
if not (ATH12K / "tools/sources.txt").is_file():
    raise SystemExit(f"Missing Ath12kWifi checkout at {ATH12K}")


def run(cmd, **kw):
    return subprocess.check_output([str(x) for x in cmd], timeout=300, **kw)


def build_ath12k(out_dir: Path) -> list[Path]:
    out_dir.mkdir(parents=True, exist_ok=True)
    raw = out_dir / "raw"
    raw.mkdir(exist_ok=True)
    if not (ATH12K / "out/ath12k-src").is_dir():
        run(["bash", ATH12K / "tools/fetch-sources.sh"])
        run(["bash", ATH12K / "tools/prepare.sh"])
    elif not (ATH12K / "out/source-identity.json").is_file():
        run(["bash", ATH12K / "tools/prepare.sh"])

    clang = run(["xcrun", "-f", "clang"], text=True).strip()
    resource = run([clang, "-print-resource-dir"], text=True).strip() + "/include"
    flags = [
        "-target", TRIPLE, "-mkernel", "-Oz", "-g0", "-ffreestanding", "-fno-builtin",
        "-fno-common", "-fno-strict-aliasing", "-fwrapv", "-fno-stack-protector",
        "-Wno-incompatible-pointer-types", "-Wno-error", "-fno-delete-null-pointer-checks",
        "-mgeneral-regs-only", "-momit-leaf-frame-pointer", "-std=gnu11", "-w",
        f"-fmacro-prefix-map={ATH12K}=Ath12kWifi",
        "-DCONFIG_CFG80211=1", "-DCONFIG_MAC80211=1",
        "-DCONFIG_MAC80211_STA_HASH_MAX_SIZE=0", '-DCONFIG_MAC80211_RC_DEFAULT=""',
        "-nostdinc", "-isystem", str(ATH12K / "shim/libc"), "-isystem", resource,
        "-include", "lx_pci.h",
        "-I", str(ATH12K / "shim/include"), "-I", str(ATH12K / "include"),
        "-I", str(ATH12K / "out/pinned"), "-I", str(ATH12K / "src"),
        "-I", str(ATH12K / "out"),
    ]
    trees = {
        "ath12k": ["-I", str(ATH12K / "out/ath12k-src"), "-I", str(ATH12K / "out/ath12k-src/wifi7")],
        "mhi": ["-I", str(ATH12K / "out/mhi-src")],
        "qmi": ["-I", str(ATH12K / "out/os-src")],
    }
    trees.update({name: ["-I", str(ATH12K / "out" / name)] for name in ("mac80211", "cfg80211")})
    trees["generated"] = trees["cfg80211"]
    trees["crypto"] = ["-I", str(ATH12K / "shim/crypto"), "-I", str(ATH12K / "out/crypto")]

    jobs = []
    for line in (ATH12K / "tools/sources.txt").read_text().splitlines():
        line = line.strip()
        if not line or line.startswith("#"):
            continue
        tree, _, name = line.partition(":") if ":" in line else ("", "", line)
        if tree == "ath12k":
            src = ATH12K / "out/ath12k-src" / name
        elif tree == "mhi":
            src = ATH12K / "out/mhi-src" / name
        elif tree == "qmi":
            src = ATH12K / "out/os-src" / name
        elif tree in ("mac80211", "cfg80211", "crypto"):
            src = ATH12K / "out" / tree / name
        elif tree == "generated":
            src = ATH12K / "out" / name
        else:
            src = ATH12K / name
        obj = out_dir / (("w7_" if "/wifi7/" in str(src) else tree + "_" if tree else "") + src.stem + ".o")
        extra = list(trees.get(tree, trees["ath12k"] if name.startswith("src/") else []))
        if name.startswith("src/nw_cfg80211_") or name == "src/nw_awdl_bridge.c":
            extra = list(trees["cfg80211"])
        if name == "src/nw_fils.c":
            extra = list(trees["mac80211"])
        if name == "src/nw_crypto_mac80211.c":
            extra = list(trees["crypto"]) + list(trees["mac80211"])
        if tree == "crypto" and name == "aes-siv.c":
            extra += ["-Daes_siv_encrypt=nw_aes_siv_encrypt", "-Daes_siv_decrypt=nw_aes_siv_decrypt"]
        if name == "src/nw_debug.c" or (tree == "ath12k" and name == "core.c"):
            extra.append("-DCONFIG_ATH12K_DEBUG")
        jobs.append((src, obj, extra))

    def build_one(job):
        src, obj, extra = job
        raw_obj = raw / obj.name
        deps = raw_obj.with_suffix(".d")
        ident = raw_obj.with_suffix(".inputs.json")
        cmd = [clang, "-c", *extra, *flags, "-MD", "-MF", str(deps), str(src), "-o", str(raw_obj)]
        if raw_obj.exists() and ident.exists():
            rec = json.loads(ident.read_text())
            if (rec.get("schema") == 1 and rec.get("command") == cmd and
                rec.get("object_sha256") == hashlib.sha256(raw_obj.read_bytes()).hexdigest()):
                ok = True
                for path_s, digest in rec.get("dependencies", {}).items():
                    p = Path(path_s)
                    if not p.is_file() or hashlib.sha256(p.read_bytes()).hexdigest() != digest:
                        ok = False
                        break
                if ok:
                    return raw_obj
        r = subprocess.run(cmd, capture_output=True, text=True)
        if r.returncode:
            sys.stderr.write(r.stderr)
            raise SystemExit(f"Ath12kWifi compile failed: {src}")
        header_paths = shlex.split(deps.read_text().replace("\\\n", "").partition(":")[2])
        ident.write_text(json.dumps({
            "schema": 1,
            "command": cmd,
            "object_sha256": hashlib.sha256(raw_obj.read_bytes()).hexdigest(),
            "dependencies": {str(Path(p).absolute()): hashlib.sha256(Path(p).read_bytes()).hexdigest() for p in header_paths},
        }, sort_keys=True) + "\n")
        return raw_obj

    with concurrent.futures.ThreadPoolExecutor(8) as pool:
        raw_objects = list(pool.map(build_one, jobs))

    keep = {
        "_nw_wifi_start", "_nw_wifi_step", "_nw_wifi_stop", "_nw_wifi_stats", "_nw_wifi_set_events",
        "_nw_wifi_scan", "_nw_wifi_scan_frequencies", "_nw_wifi_bss_count", "_nw_wifi_bss_get",
        "_nw_wifi_connect", "_nw_wifi_disconnect", "_nw_wifi_teardown_pending", "_nw_wifi_tx",
        "_nw_wifi_status_get", "_nw_wifi_where", "_nw_wifi_power", "_nw_wifi_tx_packet",
        "_nw_wifi_tx_packet_ex", "_nw_wifi_link_state", "_nw_wifi_diag_summary",
        "_nw_wifi_country_get", "_nw_wifi_tx_reasons", "_nw_wifi_buffer_stats_get",
        "_nw_wifi_buffer_pool_configure", "_nw_wifi_buffer_pool_trim", "_nw_wifi_irq_mode",
        "_nw_wifi_irq_pending", "_nw_wifi_wait_ms", "_nw_wifi_poll", "_nw_wifi_m3_request",
        "_nw_wifi_m3_state", "_nw_wifi_control_transport_set", "_nw_wifi_control_attach",
        "_nw_wifi_control_detach", "_nw_wifi_control_receive", "_nw_wifi_control_writable",
        "_nw_wifi_control_stats_get", "_nw_wifi_set_platform",
    }
    llvm = Path(run(["brew", "--prefix", "llvm"], text=True).strip()) / "bin"
    names = set()
    for o in raw_objects:
        nm_out = run([llvm / "llvm-nm", "-g", "--defined-only", o], text=True)
        for line in nm_out.splitlines():
            parts = line.split()
            if len(parts) == 3 and parts[2] not in keep:
                names.add(parts[2])
    mapping = out_dir / "rename.txt"
    mapping.write_text("".join(f"{n} _nwk{n}\n" for n in sorted(names)))
    objs = [o for _, o, _ in jobs]
    for o in objs:
        shutil.copyfile(raw / o.name, o)
        run([llvm / "llvm-objcopy", f"--redefine-syms={mapping}", o])
    return objs


def strip_mod_init(llvm: Path, src_obj: Path, dst_obj: Path, stem_file: str):
    run([llvm / "llvm-objcopy", "--remove-section=__DATA,__mod_init_func",
         f"--globalize-symbol=__GLOBAL__sub_I_{stem_file}", src_obj, dst_obj])


cxx_rec = load_recipe("build/xnu/ios-obj/DEVELOPMENT_ARM64_BCM2837/iokit/DEVELOPMENT/IOPlatformExpert.cpo.json")
bsd_rec = load_recipe("build/xnu/ios-obj/DEVELOPMENT_ARM64_BCM2837/bsd/DEVELOPMENT/kern_exec.o.json")
c_rec = load_recipe("build/xnu/ios-obj/DEVELOPMENT_ARM64_BCM2837/osfmk/DEVELOPMENT/pe_kprintf.o.json") if (
    ROOT / "build/xnu/ios-obj/DEVELOPMENT_ARM64_BCM2837/osfmk/DEVELOPMENT/pe_kprintf.o.json"
).is_file() else bsd_rec

inc = [
    "-I", str(WIFI27),
    "-I", str(WIFI_COMMON),
    "-I", str(DEVICE / "native/input"),
    "-I", str(DEVICE / "native/ufs-read"),
    "-I", str(ATH12K / "include"),
]

compile_from_record(cxx_rec, WIFI27 / "ZornWifiProbe27.cpp", OUT / "ZornWifiProbe27.o", inc)
compile_from_record(cxx_rec, WIFI27 / "ZornWcnPower.cpp", OUT / "ZornWcnPower.o", inc)
compile_from_record(cxx_rec, WIFI27 / "WifiNet.cpp", OUT / "WifiNet.o", inc)
compile_from_record(cxx_rec, WIFI27 / "NetworkStackProbe.cpp", OUT / "NetworkStackProbe.o", inc)
compile_from_record(bsd_rec, WIFI27 / "WifiFirmware.c", OUT / "WifiFirmware.o", inc)
compile_from_record(c_rec, WIFI27 / "ZornWifiGlue27.c", OUT / "ZornWifiGlue27.o", inc)

llvm = Path(run(["brew", "--prefix", "llvm"], text=True).strip()) / "bin"
strip_mod_init(llvm, OUT / "WifiNet.o", OUT / "WifiNet.late.o", "WifiNet.cpp")
strip_mod_init(llvm, OUT / "NetworkStackProbe.o", OUT / "NetworkStackProbe.late.o", "NetworkStackProbe.cpp")

ath_objs = build_ath12k(OUT / "ath12k-wifi")

all_objs = [
    OUT / "ZornWifiProbe27.o",
    OUT / "ZornWcnPower.o",
    OUT / "WifiNet.late.o",
    OUT / "NetworkStackProbe.late.o",
    OUT / "WifiFirmware.o",
    OUT / "ZornWifiGlue27.o",
    *ath_objs,
]
archive = OUT / "libZornWifi27.a"
archive.unlink(missing_ok=True)
run(["xcrun", "ar", "rcs", archive, *all_objs])
print(f"ZornWifi27: archived {len(all_objs)} objects -> {archive}")
