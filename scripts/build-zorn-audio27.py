#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause-Patent
"""Build K80 SM8650 pure-kernel audio archive libZornAudio27.a for iOS 27 (arm64e, 16 KiB pages).

Reuses:
  - Upstream UniXNU/drivers/NativeIOA2Audio (abi/ios27-24A446-v57ap, 197/197 PAC vtable check)
  - K80 ADSP/AudioReach/SmartPA/SoundWire helpers from drivers/ZornAudio and
    patches/ios26-from-scratch/k80-xnu-overlay/iokit/Kernel/houji-ufs-root/battery
  - native/audio27/ZornAudioProbe27.cpp
Note: QcomRpmh.c is intentionally omitted here because libZornGpu27.a already exports qcom_rpmh_*.
"""
import hashlib
import json
import os
from pathlib import Path
import runpy
import shutil
import subprocess
import sys

ROOT = Path.cwd()
DEVICE = Path(
    os.environ.get("UNIXNU_DEVICE")
    or json.loads((ROOT.parents[1] / "state.json").read_text())["device"]
).resolve()
UPSTREAM = DEVICE.parent / "UniXNU"
IOA2 = UPSTREAM / "drivers/NativeIOA2Audio"
AUDIO27 = DEVICE / "native/audio27"
ZORNAUDIO = DEVICE / "drivers/ZornAudio"
BATTERY_HELPERS = DEVICE / "patches/ios26-from-scratch/k80-xnu-overlay/iokit/Kernel/houji-ufs-root/battery"
ZORN_BATTERY = ZORNAUDIO / "battery"
OUT = ROOT / "build/zorn-audio27"
OUT.mkdir(parents=True, exist_ok=True)

sys.path.insert(0, str(ROOT / "scripts"))
from kernel_target import ARCH, IOS_VERSION, TRIPLE

if ARCH != "arm64e" or not IOS_VERSION.startswith("27."):
    raise SystemExit(f"build-zorn-audio27.py requires arm64e iOS 27, got {ARCH} {IOS_VERSION}")


def run(cmd, **kw):
    subprocess.check_call([str(x) for x in cmd], **kw)


def sdk_and_tools():
    sdk = os.environ.get("UNIXNU_KERNEL_SDK")
    tools_dir = os.environ.get("UNIXNU_KERNEL_TOOLS")
    if sdk and tools_dir:
        base = Path(tools_dir)
        return Path(sdk), str(base / "clang"), str(base / "ar")
    sdk_out = subprocess.check_output(["xcrun", "--sdk", "iphoneos", "--show-sdk-path"], text=True).strip()
    clang = subprocess.check_output(["xcrun", "--sdk", "iphoneos", "--find", "clang"], text=True).strip()
    ar = subprocess.check_output(["xcrun", "--sdk", "iphoneos", "--find", "ar"], text=True).strip()
    return Path(sdk_out), clang, ar


def load_recipe(rel_path: str) -> dict:
    return json.loads((ROOT / rel_path).read_text().strip().rstrip(","))


def compile_from_record(recipe: dict, src: Path, dst: Path, extra=(), *, emit_asm: bool = False):
    cmd, args, i = [], recipe["arguments"], 0
    replaced = False
    while i < len(args):
        val = args[i]
        if val == recipe["file"]:
            cmd.append(str(src))
            replaced = True
        elif val == "-c" and emit_asm:
            cmd.append("-S")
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
    if emit_asm and "-S" not in cmd:
        cmd.append("-S")
    cmd += [
        "-Oz", "-mgeneral-regs-only",
        "-Wno-unused-parameter", "-Wno-unused-function",
        "-Wno-c99-designator", "-Wno-reorder-init-list",
        "-Wno-deprecated-enum-enum-conversion", "-Wno-unnecessary-virtual-specifier",
        "-Werror" if src.parent.name == "ZornSensors" else "-Wno-error",
        "-I", str(ROOT / ".cache/xnu-work/osfmk"),
        "-I", str(ROOT / ".cache/xnu-work/bsd"),
        *extra,
    ]
    run(cmd, cwd=recipe["directory"])


def find_kernelcache() -> Path:
    candidates = [
        ROOT.parents[1] / "ipsw/24A446/kernelcache.decompressed",
        DEVICE.parent / "out/zorn-official-ios27/ipsw/24A446/kernelcache.decompressed",
    ]
    for p in candidates:
        if p.is_file():
            return p.resolve()
    raise SystemExit("Missing decompressed 24A446 kernelcache for NativeIOA2Audio PAC verification")


def sensor_registry():
    """Build private lookup tables outside the device checkout."""
    persist = os.environ.get("ZORN_SENSOR_PERSIST_DIR")
    root = (Path(persist).expanduser() if persist else
            DEVICE.parent / "out/zorn-official-ios27/firmware/sensors/persist") / "registry"
    target = OUT / "ZornSensorRegistry.h"
    if target.resolve().is_relative_to(DEVICE) or target.is_symlink():
        raise SystemExit("Sensor registry requires an external build directory")
    blob = bytearray()
    version = root / "sns_reg_version"
    if version.is_symlink() or not version.is_file() or version.stat().st_size > 64:
        raise SystemExit("Missing or invalid sensor registry version")
    value = version.read_text(encoding="ascii").strip()
    if not value.startswith("version=") or not value[8:].isdigit():
        raise SystemExit("Invalid sensor registry version")
    lines = [f'#define ZORN_REG_VERSION "{value}"',
             "struct SensorEntry { const char *name; uint32_t offset, size; int64_t mtime; };"]
    names = set()
    metadata = {}
    for group, folder in (("Reg", root / "registry"), ("Extra", root)):
        if folder.is_symlink() or not folder.resolve().is_relative_to(root.resolve()):
            raise SystemExit("Invalid sensor registry directory")
        entries = []
        for path in sorted(folder.iterdir()):
            if path.is_symlink():
                raise SystemExit("Unexpected symlink in sensor registry")
            if not path.is_file() or path.name.startswith("."):
                continue
            if not path.name.isascii() or len(path.name) > 254 or path.stat().st_size > 1048576:
                raise SystemExit("Invalid sensor registry entry")
            if group == "Extra" and path.name not in ("parsed_file_list.csv", "sns_reg_version"):
                continue
            data = path.read_bytes()
            if group == "Reg":
                names.add(path.name)
            if path.name in ("parsed_file_list.csv", "sns_reg_config"):
                metadata[path.name] = data
            entries.append(f"{{{json.dumps(path.name)}, {len(blob)}, {len(data)}, {int(path.stat().st_mtime)}}},")
            blob.extend(data)
        if not entries or len(blob) > 4194304:
            raise SystemExit("Empty or oversized sensor registry")
        lines += [f"static const SensorEntry k{group}Entries[] = {{", *entries, "};",
                  f"constexpr uint32_t k{group}Count = {len(entries)};"]
    # The CSV indexes parsed groups. Source JSON mtimes live in the parsed
    # sns_reg_config group and are independent of the host extraction time.
    listed = metadata.get("parsed_file_list.csv", b"").decode("ascii").splitlines()
    if not listed or not names.issuperset(listed):
        raise SystemExit("Incomplete sensor registry for parsed_file_list.csv")
    cfg = json.loads(metadata.get("sns_reg_config", b"{}")).get("sns_reg_config", {})
    sources = {}
    for name, item in cfg.items():
        if not name.endswith(".json"):
            continue
        if (not name.isascii() or not name.isprintable() or "/" in name or len(name) > 254
                or not isinstance(item, dict) or not str(item.get("data")).isdigit()):
            raise SystemExit("Invalid sensor JSON metadata")
        sources[name] = int(item["data"])
    if not sources or max(sources.values()) >= 1 << 63:
        raise SystemExit("Missing or invalid sensor JSON timestamps")
    # Preserve firmware order in the manifest, sort only the binary search table.
    manifest = ("\n".join(sources) + "\n").encode("ascii")
    stub = len(blob)
    blob.extend(b"{}\n")
    config = {name: (stub, 3, stamp) for name, stamp in sources.items()}
    config["json.lst"] = (len(blob), len(manifest), max(sources.values()))
    blob.extend(manifest)
    if len(blob) > 4194304:
        raise SystemExit("Oversized sensor registry")
    lines.append("static const SensorEntry kConfigEntries[] = {")
    for name, (offset, size, stamp) in sorted(config.items()):
        lines.append(f"{{{json.dumps(name)}, {offset}, {size}, {stamp}}},")
    lines += ["};", f"constexpr uint32_t kConfigCount = {len(config)};"]
    lines.append("static const uint8_t kRegBlob[] = {")
    for i in range(0, len(blob), 32):
        lines.append(",".join(map(str, blob[i:i+32])) + ",")
    target.write_text("\n".join([*lines, "};", ""]))


def main():
    sdk, clang, ar = sdk_and_tools()
    c_rec_path = "build/xnu/ios-obj/DEVELOPMENT_ARM64_BCM2837/osfmk/DEVELOPMENT/pe_kprintf.o.json"
    if not (ROOT / c_rec_path).is_file():
        c_rec_path = "build/xnu/ios-obj/DEVELOPMENT_ARM64_BCM2837/bsd/DEVELOPMENT/kern_exec.o.json"
    c_recipe = load_recipe(c_rec_path)
    cxx_recipe = load_recipe("build/xnu/ios-obj/DEVELOPMENT_ARM64_BCM2837/iokit/DEVELOPMENT/IOPlatformExpert.cpo.json")

    objs: list[Path] = []

    # 1. Upstream NativeIOA2Audio (v57ap ABI, 197/197 PAC vtable verification)
    ioa2_inc = IOA2 / "include"
    ioa2_core = OUT / "NativeIOA2Core.o"
    ioa2_bind = OUT / "IOAudio2Bindings.o"
    ioa2_raw_s = OUT / "NativeIOA2Audio.raw.s"
    ioa2_s = OUT / "NativeIOA2Audio.s"
    ioa2_late = OUT / "NativeIOA2Audio.late.o"

    run([
        clang, "-target", TRIPLE, "-isysroot", str(sdk),
        "-std=c11", "-Oz", "-mkernel", "-fapple-kext", "-ffreestanding", "-mgeneral-regs-only",
        "-Wall", "-Wextra", "-Werror",
        "-I", str(ioa2_inc),
        "-c", str(IOA2 / "src/NativeIOA2Core.c"), "-o", str(ioa2_core),
    ])
    run([
        clang, "-target", TRIPLE, "-isysroot", str(sdk),
        "-c", str(IOA2 / "abi/ios27-24A446-v57ap/IOAudio2Bindings.S"), "-o", str(ioa2_bind),
    ])
    compile_from_record(
        cxx_recipe, IOA2 / "src/NativeIOA2Audio.cpp", ioa2_raw_s,
        extra=("-I", str(ioa2_inc)),
        emit_asm=True,
    )
    kc = find_kernelcache()
    run([
        sys.executable, str(IOA2 / "scripts/patch_ioa2_asm.py"),
        "--abi", "ios27-24A446-v57ap",
        "--vtable-va", "0xfffffe00082d4408",
        "--in", str(ioa2_raw_s),
        "--out", str(ioa2_s),
        "--kernelcache", str(kc),
    ])
    run([
        clang, "-target", TRIPLE, "-isysroot", str(sdk),
        "-c", str(ioa2_s), "-o", str(ioa2_late),
    ])
    objs.extend([ioa2_core, ioa2_bind, ioa2_late])

    # 2. K80 ADSP/AudioReach/SmartPA/SoundWire/MPSS/IPA C sources (QcomRpmh.c comes from libZornGpu27.a)
    smmu_kit = UPSTREAM / "kits/ArmSmmu4K"
    qcom_bb = UPSTREAM / "drivers/QcomBaseband"
    qcom_ipa = qcom_bb / "ipa"
    ipa_api = """Build BuildUpper EncodeContext ValidateContextReadback ProgramDisabledContext
        ObserveOwnedContext SynchronizeOwnedContext SyncContextTlb SyncContextTlbPages
        InvalidateAllOwnedContext WriteContextTtbr0 DisableOwnedContext LivePrepare LiveAudit
        LiveUpdate LiveAuditContext LiveUpdateContext LiveUpdateContextBatch LiveMapContextBatchExclusive
        CheckFaultedStreams AttachStreams ObserveStreams ObserveOwnedStreams FaultStreams"""
    ipa_flags = tuple(f"-DArmSmmu4K{name}=ZornIpa{name}" for name in ipa_api.split())

    audio_helper_mod = runpy.run_path(str(DEVICE / "scripts/build-zorn-audio.py"))
    mpss_glink_src = audio_helper_mod["modem_poll"](ZORNAUDIO / "QcomGlink.c", ZORNAUDIO, OUT)

    common_inc = (
        "-I", str(ZORNAUDIO),
        "-I", str(ZORN_BATTERY),
        "-I", str(DEVICE / "drivers/ZornSensors"),
        "-I", str(BATTERY_HELPERS),
        "-I", str(ioa2_inc),
        "-I", str(AUDIO27),
        "-I", str(smmu_kit),
        "-I", str(qcom_ipa),
        "-DUNIXNU_IOS26=0",
    )
    c_sources = [
        *(DEVICE / "drivers/ZornSensors" / name for name in
          ("SensorsFixed.c", "SensorsOrient.c", "SensorsCompass.c")),
        ZORN_BATTERY / "HoujiBattmgr.c",
        BATTERY_HELPERS / "FatVolume.c",
        BATTERY_HELPERS / "QcomMdt.c",
        BATTERY_HELPERS / "QcomQmp.c",
        BATTERY_HELPERS / "QcomSmem.c",
        BATTERY_HELPERS / "QcomSmp2p.c",
        ZORNAUDIO / "GeniI2c.c",
        ZORNAUDIO / "QcomGlink.c",
        ZORNAUDIO / "QcomQrtr.c",
        ZORNAUDIO / "ShengGpr.c",
        ZORNAUDIO / "ShengAudioReach.c",
        ZORNAUDIO / "ZornAdspQrtr.c",
        mpss_glink_src,
        *(smmu_kit / f"ArmSmmu4K{suffix}.c" for suffix in ("", "Context", "Program", "Live", "Streams")),
    ]
    for src in c_sources:
        obj = OUT / f"za27_{src.stem}.o"
        extra = ("-std=gnu11", *common_inc)
        if src.name == "ZornAdspQrtr.c":
            extra = (*extra, "-DZORN_SENSORS27=1")
        if src.parent == smmu_kit:
            extra = (*extra, *ipa_flags)
        compile_from_record(c_recipe, src, obj, extra=extra)
        objs.append(obj)

    # 3. K80 ADSP/Firmware/MPSS/Audio27 C++ sources
    sensor_registry()
    cxx_sources = [
        DEVICE / "drivers/ZornSensors/ZornSensorFastRpc.cpp",
        ZORNAUDIO / "ZornModemFirmware.cpp",
        ZORNAUDIO / "ZornAdsp.cpp",
        ZORNAUDIO / "ZornAdspTransport.cpp",
        ZORNAUDIO / "battery/HoujiBattery.cpp",
        DEVICE / "drivers/ZornSensors/ZornSensors.cpp",
        AUDIO27 / "ZornAudioProbe27.cpp",
    ]
    for src in cxx_sources:
        obj = OUT / f"za27_{src.stem}.cpo"
        extra = common_inc
        if src.name == "ZornAdspTransport.cpp":
            extra = (
                *extra,
                "-DZORN_SENSORS27=1",
                "-DZORN_MPSS_LOWDMA=1",
                "-DZORN_MPSS_PASSIVE_OPEN=1",
                "-DZORN_MPSS_IPA_TABLES=1",
                "-DZORN_QCOM_BASEBAND=1",
                *ipa_flags,
            )
        elif src.name == "ZornSensorFastRpc.cpp":
            extra = (*extra, "-I", str(OUT))
        elif src.name == "ZornAudioProbe27.cpp":
            extra = (*extra, "-DZORN_QCOM_BASEBAND=1")
        compile_from_record(cxx_recipe, src, obj, extra=extra)
        objs.append(obj)

    # 4. Upstream QcomBaseband prepared for K80 MPSS
    bb_src = qcom_bb / "baseband"
    bb_work = OUT / "qcom-baseband"
    if bb_work.exists():
        shutil.rmtree(bb_work)
    shutil.copytree(bb_src, bb_work, ignore=shutil.ignore_patterns(".DS_Store"))
    prep_mod = runpy.run_path(str(DEVICE / "scripts/prepare-zorn-baseband.py"))
    (bb_work / "coachz_baseband.cpp").write_text(prep_mod["prepare"](bb_src))
    (bb_work / "coachz_bb_qmux.h").write_text(prep_mod["prepare_qmux_header"](bb_src))
    (bb_work / "coachz_bb_sahara.h").write_text(prep_mod["prepare_sahara_header"](bb_src))
    bb_obj = OUT / "za27_qcom_baseband.cpo"
    compile_from_record(
        cxx_recipe, bb_work / "coachz_baseband.cpp", bb_obj,
        extra=(
            "-DQCOM_BASEBAND_MODEM_RX_ENDPOINT=2u",
            "-DQCOM_BASEBAND_MODEM_TX_ENDPOINT=24u",
            "-DQCOM_BASEBAND_DAP_FIRST=9u",
            "-DQCOM_BASEBAND_DAP_SECOND=0u",
            "-DQCOM_BASEBAND_DL_MAX_DATAGRAMS=32u",
            "-DQCOM_BASEBAND_DL_MAX_BYTES=32768u",
            "-I", str(ZORNAUDIO),
            "-I", str(smmu_kit),
            "-I", str(qcom_ipa),
            "-I", str(bb_work),
        ),
    )
    objs.append(bb_obj)

    archive = OUT / "libZornAudio27.a"
    archive.unlink(missing_ok=True)
    run([ar, "rcs", str(archive), *[str(o) for o in objs]])
    digest = hashlib.sha256(archive.read_bytes()).hexdigest()
    print(f"ZornAudio27: built {archive} ({len(objs)} objects, sha256={digest[:16]}...)")


if __name__ == "__main__":
    main()
