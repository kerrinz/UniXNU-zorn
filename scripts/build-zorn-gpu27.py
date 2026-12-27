#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause-Patent
"""Build Redmi K80 (zorn, SM8650 / Adreno 750) GPU archive libZornGpu27.a for iOS 27 (16 KiB CPU + 4 KiB GPU).

Self-contained builder using official UniXNU kits (ArmSmmu4K, AdrenoFirmware, AdrenoPM4, Adreno740)
plus K80 SM8650 A750 board modules in native/gpu27/ and user-extracted K80 GPU firmware.
"""
import concurrent.futures
import hashlib
import json
import os
from pathlib import Path
import struct
import subprocess
import sys
import xml.etree.ElementTree as ET

ROOT = Path.cwd()
DEVICE = Path(os.environ.get("UNIXNU_DEVICE") or json.loads((ROOT.parents[1] / "state.json").read_text())["device"]).resolve()
UPSTREAM = DEVICE.parent / "UniXNU"
GPU27 = DEVICE / "native/gpu27"
OUT = ROOT / "build/zorn-gpu27"
OUT.mkdir(parents=True, exist_ok=True)

sys.path.insert(0, str(ROOT / "scripts"))
from kernel_target import ARCH, IOS_VERSION, TRIPLE

if ARCH != "arm64e" or not IOS_VERSION.startswith("27."):
    raise SystemExit(f"build-zorn-gpu27.py requires arm64e iOS 27, got {ARCH} {IOS_VERSION}")

# Locate user-extracted K80 GPU firmware (never committed to git).
fw_dir = Path(os.environ.get("UNIXNU_ZORN_GPU_FW") or (DEVICE.parent / "out/zorn-official-ios27/firmware/gpu")).resolve()
for req in ("gmu_gen70900.bin", "gen70900_sqe.fw", "gen70900_zap.mbn"):
    if not (fw_dir / req).is_file():
        raise SystemExit(f"Missing K80 GPU firmware {fw_dir / req}; run scripts/extract-k80-firmware.py first")


def sha256_bytes(data: bytes) -> str:
    return hashlib.sha256(data).hexdigest()


def c_hex_bytes(hex_digest: str) -> str:
    return ", ".join(f"0x{b:02x}" for b in bytes.fromhex(hex_digest))


def parse_zap_elf(zap: bytes) -> dict:
    if len(zap) < 52 or zap[:4] != b"\x7fELF" or zap[4] != 1:
        raise SystemExit("Expected ELF32 gen70900_zap.mbn")
    e_phoff, = struct.unpack_from("<I", zap, 28)
    e_phentsize, e_phnum = struct.unpack_from("<HH", zap, 42)
    hdr_end = e_phoff + e_phentsize * e_phnum
    hash_off = hash_bytes = load_off = load_filesz = load_memsz = 0
    for i in range(e_phnum):
        p_type, p_off, _p_vaddr, _p_paddr, p_filesz, p_memsz, p_flags, _p_align = struct.unpack_from(
            "<8I", zap, e_phoff + i * e_phentsize
        )
        if p_type == 0 and (p_flags & 0x07000000) == 0x02000000:
            hash_off, hash_bytes = p_off, p_filesz
        elif p_type == 1 and p_memsz > 0:
            load_off, load_filesz, load_memsz = p_off, p_filesz, p_memsz
    if not hash_bytes or not load_memsz:
        raise SystemExit("Failed to parse ELF32 hash/load segments from gen70900_zap.mbn")
    relocated = (load_memsz + 0xfff) & ~0xfff
    return {
        "IMAGE_BYTES": len(zap),
        "PHYSICAL_BASE": 0x9b09a000,
        "PHYSICAL_BYTES": 0x2000,
        "METADATA_BYTES": hdr_end + hash_bytes,
        "ELF_HEADER_BYTES": hdr_end,
        "HASH_OFFSET": hash_off,
        "HASH_BYTES": hash_bytes,
        "LOAD_OFFSET": load_off,
        "LOAD_FILE_BYTES": load_filesz,
        "LOAD_MEMORY_BYTES": load_memsz,
        "RELOCATED_BYTES": relocated,
    }


def generate_k80_headers(out: Path) -> None:
    mesa_reg = UPSTREAM / ".cache/mesa-work/src/freedreno/registers/adreno"
    if not (mesa_reg / "a6xx.xml").is_file():
        raise SystemExit(f"Missing Mesa register XMLs at {mesa_reg}")
    a6xx_xml = ET.fromstring((mesa_reg / "a6xx.xml").read_bytes())
    gmu_xml = ET.fromstring((mesa_reg / "a6xx_gmu.xml").read_bytes())
    XML = {"r": "http://nouveau.freedesktop.org/"}
    trees = [a6xx_xml, gmu_xml]

    def find_reg(name: str, domain: str = "A6XX", variants: str | None = None):
        matches = []
        for t in trees:
            for sec in t.findall("r:domain", XML):
                if sec.get("name") != domain:
                    continue
                for node in sec:
                    if node.get("name") != name or "offset" not in node.attrib:
                        continue
                    if variants is not None and node.get("variants") != variants:
                        continue
                    matches.append(node)
        if len(matches) != 1:
            pref = [m for m in matches if m.get("variants") in (None, "A6XX-A7XX", "A7XX", "A7XX-")]
            if len(pref) == 1:
                return pref[0]
            raise SystemExit(f"Ambiguous/missing register {domain}:{name} ({variants}): {len(matches)}")
        return matches[0]

    def off(name: str, domain: str = "A6XX", variants: str | None = None) -> int:
        return int(find_reg(name, domain, variants).attrib["offset"], 0)

    gmu_data = (fw_dir / "gmu_gen70900.bin").read_bytes()
    sqe_data = (fw_dir / "gen70900_sqe.fw").read_bytes()
    zap_data = (fw_dir / "gen70900_zap.mbn").read_bytes()
    gmu_sha = sha256_bytes(gmu_data)
    sqe_sha = sha256_bytes(sqe_data)
    zap_sha = sha256_bytes(zap_data)

    # 1. ShengGmuSource.h (SM8650 Adreno 750 windows, registers, 19 RSC/PDC writes, firmware hashes)
    regs = {}
    for name in (
        "GMU_CM3_ITCM_START", "GMU_CM3_DTCM_START", "GMU_CM3_SYSRESET", "GMU_CM3_BOOT_CONFIG",
        "GMU_CM3_FW_INIT_RESULT", "GMU_CM3_CFG", "GMU_HFI_QTBL_ADDR", "GMU_HFI_QTBL_INFO",
        "GMU_HFI_CTRL_INIT", "GMU_HFI_CTRL_STATUS", "GMU_HOST2GMU_INTR_SET", "GMU_GMU2HOST_INTR_CLR",
        "GMU_AO_AHB_FENCE_CTRL", "GMU_AHB_FENCE_STATUS", "GMU_SYS_BUS_CONFIG", "GMU_ICACHE_CONFIG",
        "GMU_DCACHE_CONFIG", "GMU_AHB_FENCE_RANGE_0", "GPU_GMU_AO_GMU_CGC_MODE_CNTL",
        "GPU_GMU_AO_GMU_CGC_DELAY_CNTL", "GPU_GMU_AO_GMU_CGC_HYST_CNTL",
        "GMU_AO_HOST_INTERRUPT_STATUS", "GMU_GMU2HOST_INTR_INFO",
        "GPU_RSCC_RSC_STATUS0_DRV0", "RSCC_PDC_SLAVE_ID_DRV0", "RSCC_HIDDEN_TCS_CMD0_ADDR",
        "RSCC_HIDDEN_TCS_CMD0_DATA", "RSCC_OVERRIDE_START_ADDR", "RSCC_PDC_SEQ_START_ADDR",
        "RSCC_PDC_MATCH_VALUE_LO", "RSCC_PDC_MATCH_VALUE_HI", "RSCC_SEQ_BUSY_DRV0", "RSCC_SEQ_MEM_0_DRV0",
        "GBIF_QSB_SIDE0", "GBIF_HALT", "GBIF_HALT_ACK",
    ):
        regs["REG_" + name] = off(name)
    for name in ("GPU_GMU_CX_GMU_CX_FALNEXT_INTF", "GPU_GMU_CX_GMU_CX_FAL_INTF"):
        regs["REG_" + name] = off(name, variants="A6XX")
    for num in (8, 9, 10):
        regs[f"REG_GMU_GENERAL_{num}"] = off(f"GMU_GENERAL_{num}", variants="A7XX")
    regs["REG_CX_MISC_TCM_RET_CNTL"] = off("CX_MISC_TCM_RET_CNTL", domain="A6XX_CX_MISC", variants="A7XX-")
    for name in ("RBBM_STATUS", "RBBM_STATUS3", "CP_SQE_CNTL"):
        regs["REG_" + name] = off(name, variants="A6XX-A7XX")
    for name in ("GPU_SEQ_START_ADDR", "GPU_ENABLE_PDC"):
        v = off(name, domain="A6XX_PDC")
        regs["REG_" + name] = v
        regs["REG_PDC_" + name] = v

    ao_node = find_reg("GMU_AO_HOST_INTERRUPT_STATUS")
    ao_bits = {bf.get("name"): int(bf.attrib["pos"]) for bf in ao_node.findall("r:bitfield", XML)}
    ao_fatal = sum(1 << ao_bits[k] for k in ("WDOG_BITE", "FENCE_ERR", "HOST_AHB_BUS_ERROR"))

    # SM8650 GMU windows: [0]=gmu, [1]=rscc, [2]=gmu_pdc, [3]=gpu, [4]=cx_misc
    windows = [
        (0x03d68000, 0x37000),
        (0x03d50000, 0x10000),
        (0x0b290000, 0x10000),
        (0x03d00000, 0x40000),
        (0x03d9e000, 0x2000),
    ]
    seq0 = regs["REG_RSCC_SEQ_MEM_0_DRV0"]
    setup = [
        (1, 4 * regs["REG_GPU_RSCC_RSC_STATUS0_DRV0"], 1 << 24),
        (1, 4 * regs["REG_RSCC_PDC_SLAVE_ID_DRV0"], 1),
        (1, 4 * regs["REG_RSCC_HIDDEN_TCS_CMD0_DATA"], 0),
        (1, 4 * regs["REG_RSCC_HIDDEN_TCS_CMD0_ADDR"], 0),
        (1, 4 * (regs["REG_RSCC_HIDDEN_TCS_CMD0_DATA"] + 2), 0),
        (1, 4 * (regs["REG_RSCC_HIDDEN_TCS_CMD0_ADDR"] + 2), 0),
        (1, 4 * (regs["REG_RSCC_HIDDEN_TCS_CMD0_DATA"] + 4), 0x80000000),
        (1, 4 * (regs["REG_RSCC_HIDDEN_TCS_CMD0_ADDR"] + 4), 0),
        (1, 4 * regs["REG_RSCC_OVERRIDE_START_ADDR"], 0),
        (1, 4 * regs["REG_RSCC_PDC_SEQ_START_ADDR"], 0x4520),
        (1, 4 * regs["REG_RSCC_PDC_MATCH_VALUE_LO"], 0x4510),
        (1, 4 * regs["REG_RSCC_PDC_MATCH_VALUE_HI"], 0x4514),
        (1, 4 * (seq0 + 0), 0xeaaae5a0),
        (1, 4 * (seq0 + 1), 0xe1a1ebab),
        (1, 4 * (seq0 + 2), 0xa2e0a581),
        (1, 4 * (seq0 + 3), 0xecac82e2),
        (1, 4 * (seq0 + 4), 0x0020edad),
        (2, 4 * regs["REG_PDC_GPU_SEQ_START_ADDR"], 0),
        (2, 4 * regs["REG_PDC_GPU_ENABLE_PDC"], 0x80000001),
    ]
    lines = [
        "/* Generated K80 SM8650 A750 GMU inputs. */", "#pragma once",
        "#include <stdint.h>", "#include <stddef.h>",
        *(f"#define {k} UINT32_C({v:#x})" for k, v in regs.items()),
        "#define SHENG_GMU_CHIP_ID 0x43051401u",
        "#define SHENG_GMU_FW_CHIP_ID 0x7090000u",
        "#define SHENG_GMU_CORE_GPU_DELTA 0x68000u",
        f"#define SHENG_GMU_FIRMWARE_BYTES {len(gmu_data):#x}u",
        f"#define SHENG_GMU_AO_FATAL_MASK {ao_fatal:#x}u",
        "#define SHENG_GMU_CM3_FATAL_MASK 0x100000u",
        f"#define SHENG_GMU_RSC_SETUP_COUNT {len(setup)}u",
        "#define SHENG_GMU_STARTUP_TIMEOUT_US 100000u",
        f"static const uint8_t sheng_gmu_firmware_sha256[32] = {{{c_hex_bytes(gmu_sha)}}};",
        f"#define PAD_A750_SQE_BYTES {len(sqe_data)}u",
        f"static const uint8_t pad_a750_sqe_sha256[32] = {{{c_hex_bytes(sqe_sha)}}};",
        "static const uint64_t sheng_gmu_window_physical[5] = {" + ", ".join(f"{b:#x}" for b, _ in windows) + "};",
        "static const size_t sheng_gmu_window_bytes[5] = {" + ", ".join(f"{s:#x}" for _, s in windows) + "};",
        "typedef struct { unsigned window; size_t byte_offset; uint32_t value; } ShengGmuSetupWrite;",
        "static const ShengGmuSetupWrite sheng_gmu_rsc_setup[] = {",
        *(f"    {{{w}, {o:#x}, {v:#x}u}}," for w, o, v in setup),
        "};", "",
    ]
    (out / "ShengGmuSource.h").write_text("\n".join(lines))

    # 2. ShengGmuVotesSource.h & ShengGmuCommandDbSource.h & PadA750DcvsSource.h
    # K80 pineapple-v2-gpu-pwrlevels.dtsi (bin 0: 231..903 MHz) & pineapple-gpu.dtsi DDR BW table
    ddr_kbps = [0, 2188000, 3072000, 6220000, 6832000, 8368000, 10944000, 12748000, 14744000, 16896000]
    gpu_opps = [
        (0, 0, 0),
        (231_000_000, 48, ddr_kbps[1]),   # LOW_SVS_D2
        (310_000_000, 56, ddr_kbps[1]),   # LOW_SVS_D1
        (366_000_000, 60, ddr_kbps[3]),   # LOW_SVS_D0
        (422_000_000, 64, ddr_kbps[5]),   # LOW_SVS
        (500_000_000, 80, ddr_kbps[5]),   # LOW_SVS_L1
        (578_000_000, 128, ddr_kbps[5]),  # SVS
        (629_000_000, 144, ddr_kbps[6]),  # SVS_L0
        (680_000_000, 192, ddr_kbps[7]),  # SVS_L1
        (720_000_000, 224, ddr_kbps[7]),  # SVS_L2
        (770_000_000, 256, ddr_kbps[7]),  # NOM
        (834_000_000, 320, ddr_kbps[8]),  # NOM_L1
        (903_000_000, 384, ddr_kbps[9]),  # TURBO
    ]
    gmu_opps = [
        (0, 0, 0),
        (260_000_000, 64, 0),   # LOW_SVS
        (625_000_000, 128, 0),  # SVS
    ]
    vote_lines = [
        "#include <stdint.h>",
        "#define SHENG_GMU_VOTES_CHIP_ID 0x43051401u",
        "typedef struct { uint64_t hz; uint32_t level, kbps, acd_present, acd; } ShengGmuOpp;",
        f"#define SHENG_GPU_OPPS {len(gpu_opps)}u",
        "static const ShengGmuOpp sheng_gpu_opps[] = {",
        *(f"    {{{hz}, {lvl}, {kbps}, 0, 0}}," for hz, lvl, kbps in gpu_opps),
        "};",
        f"#define SHENG_GMU_OPPS {len(gmu_opps)}u",
        "static const ShengGmuOpp sheng_gmu_opps[] = {",
        *(f"    {{{hz}, {lvl}, {kbps}, 0, 0}}," for hz, lvl, kbps in gmu_opps),
        "};",
        f"#define SHENG_GPU_BANDWIDTHS {len(ddr_kbps)}u",
        "static const uint32_t sheng_gpu_bandwidths[] = {" + ", ".join(map(str, ddr_kbps)) + "};",
        "static const AdrenoHfiBcm sheng_bcm_policy[3] = {",
        "    {.buswidth = 8, .fixed = 0, .perfmode = 0, .perfmode_kbps = 0},",
        "    {.buswidth = 4, .fixed = 0, .perfmode = 0, .perfmode_kbps = 0},",
        "    {.buswidth = 0, .fixed = 1, .perfmode = (1u << 3), .perfmode_kbps = 16500000},",
        "};", "",
    ]
    (out / "ShengGmuVotesSource.h").write_text("\n".join(vote_lines))
    (out / "ShengGmuCommandDbSource.h").write_text(
        "#define SHENG_GMU_COMMAND_DB_BASE UINT64_C(0x81c60000)\n"
        "#define SHENG_GMU_COMMAND_DB_BYTES 0x20000u\n"
    )
    (out / "PadA750DcvsSource.h").write_text(
        "static constexpr uint64_t padGpuThermalBase = 0x0c22a000;\n"
        "static constexpr int padGpuTrip = 950, padGpuHysteresis = 850;\n"
        "static constexpr unsigned padGpuMHz[] = {" +
        ", ".join(str(hz // 1_000_000) for hz, _, _ in gpu_opps) + "};\n"
        "static constexpr unsigned padGpuDdrKbps[] = {" + ", ".join(map(str, ddr_kbps)) + "};\n"
    )

    # 3. PadA750HfiSource.h (Gen7 HFI 2.6: 3 default + 14 dispatch queues = 17 headers -> 210 dwords -> 848 B aligned)
    (out / "PadA750HfiSource.h").write_text(
        "#define PAD_HFI_TABLE_DWORDS 210u\n"
        "#define PAD_HFI_RING_DWORD_OFFSET 212u\n"
        "#define PAD_HFI_QUEUE_TYPE(queue) ((((queue) == 2 ? 40u : 10u) << 8) | (queue))\n"
    )

    # 4. PadA750CpSource.h
    cp_names = (
        "GBIF_HALT", "GBIF_SCACHE_CNTL0", "GBIF_SCACHE_CNTL1",
        "RBBM_GBIF_HALT", "RBBM_INT_0_MASK", "RBBM_INT_0_STATUS",
        "RBBM_GBIF_CLIENT_QOS_CNTL", "RBBM_PERFCTR_GPU_BUSY_MASKED", "RBBM_PERFCTR_CNTL",
        "RBBM_INTERFACE_HANG_INT_CNTL", "RBBM_STATUS", "RBBM_STATUS3", "UCHE_GBIF_GX_CONFIG",
        "UCHE_TRAP_BASE", "UCHE_WRITE_THRU_BASE", "UCHE_GMEM_RANGE_MIN", "UCHE_GMEM_RANGE_MAX",
        "UCHE_CACHE_WAYS", "UCHE_CMDQ_CONFIG", "UCHE_CLIENT_PF", "CP_AHB_CNTL", "CP_APRIV_CNTL",
        "CP_BV_APRIV_CNTL", "CP_PROTECT", "CP_PROTECT_CNTL", "CP_SQE_INSTR_BASE", "CP_SQE_CNTL",
        "CP_BV_RB_RPTR_ADDR", "CP_RB_RPTR", "CP_RB_WPTR", "CP_HW_FAULT", "CP_PROTECT_STATUS",
        "RB_CMP_DBG_ECO_CNTL", "TPL1_DBG_ECO_CNTL1",
        "RBBM_CLOCK_CNTL_GLOBAL", "RBBM_CGC_GLOBAL_LOAD_CMD", "RBBM_CGC_P2S_TRIG_CMD",
        "RBBM_CGC_P2S_STATUS", "RBBM_INT_CLEAR_CMD", "RBBM_SW_RESET_CMD",
        "CP_APERTURE_CNTL_HOST", "RB_NC_MODE_CNTL", "TPL1_NC_MODE_CNTL", "SP_NC_MODE_CNTL",
        "GRAS_NC_MODE_CNTL", "UCHE_MODE_CNTL", "RBBM_NC_MODE_CNTL",
    )
    domain_a6xx = next(s for s in a6xx_xml.findall("r:domain", XML) if s.get("name") == "A6XX")
    irq_names = (
        "CP_AHB_ERROR", "RBBM_ATB_ASYNCFIFO_OVERFLOW", "RBBM_GPC_ERROR", "CP_SW", "CP_HW_ERROR",
        "PM4CPINTERRUPT", "CP_RB_DONE_TS", "CP_CACHE_FLUSH_TS", "RBBM_ATB_BUS_OVERFLOW", "RBBM_HANG_DETECT",
        "UCHE_OOB_ACCESS", "UCHE_TRAP_INTR", "TSBWRITEERROR", "SWFUSEVIOLATION",
    )
    irq_bs = next(e for e in domain_a6xx if e.get("name") == "A6XX_RBBM_INT_0_MASK" and e.tag.endswith("bitset"))
    irq_mask = sum(1 << int(f.attrib["pos"]) for f in irq_bs if f.get("name") in irq_names)

    # a730_protect 48-entry table (matching NativeAdrenoA740Protect with 0 for unused indices 45, 46)
    protect_map = {
        0: 0x13fc0000, 1: 0x0160050b, 2: 0x8000050e, 3: 0x80000510, 4: 0x80000534,
        5: 0x027405fb, 6: 0x87a40699, 7: 0x802008a0, 8: 0x809008ab, 9: 0x800408de,
        10: 0x052c08e7, 11: 0x81340900, 12: 0x82c8098d, 13: 0x86f80a41, 14: 0x80040df0,
        15: 0x80000e01, 16: 0x80200e07, 17: 0x830c3c00, 18: 0x7ffc3cc4, 19: 0x873c8630,
        20: 0x80008e00, 21: 0x80008e08, 22: 0x807c8e50, 23: 0x8a008e80, 24: 0x876c9624,
        25: 0x80009e40, 26: 0x80349e64, 27: 0x861c9e78, 28: 0x873ca630, 29: 0x8000ae02,
        30: 0x803cae50, 31: 0x800cae66, 32: 0x800cae6f, 33: 0x800cb604, 34: 0xbffcec00,
        35: 0x7ffcfc00, 36: 0x814d8400, 37: 0x00118454, 38: 0xfffd8459, 39: 0xfffda459,
        40: 0xfffdc459, 41: 0x910df400, 42: 0x01edf844, 43: 0x8001f860, 44: 0x80a9f878,
        45: 0, 46: 0, 47: 0x8001f8c0,
    }
    pwrup = [
        0x0e09, 0x0e0a, 0x0e07, 0x0e08, 0x0e0b, 0x0e0c, 0x0e0d, 0x0e0e,
        0x0e17, 0x0e01, 0x8e08, 0x8e28, 0x8e50, 0x0e3a, 0x0e19, 0xb602,
    ]
    cp_lines = [
        "#pragma once", "#include <stdint.h>",
        *(f"#define PAD_CP_{n} {off(n):#x}u" for n in cp_names),
        "#define PAD_CP_A750_GMU_CGC_MODE 0x00020202u",
        f"#define PAD_CP_A750_GPU_IRQ_MASK {irq_mask:#x}u",
        "static const uint32_t pad_a750_cp_powerup[] = {" + ", ".join(hex(x) for x in pwrup) + "};",
        "static const uint32_t pad_a750_cp_protect[] = {",
        *(f"    {protect_map[i]:#010x}," for i in range(48)),
        "};", "",
    ]
    (out / "PadA750CpSource.h").write_text("\n".join(cp_lines))

    # 5. PadA750ZapSource.h
    zap_info = parse_zap_elf(zap_data)
    zap_lines = [
        "#pragma once", "#include <stdint.h>",
        *(f"#define PAD_ZAP_{k} UINT64_C({v:#x})" for k, v in zap_info.items()),
        f"static const uint8_t pad_a750_zap_sha256[32] = {{{c_hex_bytes(zap_sha)}}};", "",
    ]
    (out / "PadA750ZapSource.h").write_text("\n".join(zap_lines))


generate_k80_headers(OUT)

# Compile source views with 16 KiB CPU / 4 KiB GPU and Gen7 HFI 2.6 adaptations.
def compile_source_view(source: Path, replacements: dict, prefix: str = "") -> Path:
    contents = source.read_text(encoding="utf-8")
    for old, rep in replacements.items():
        new, expected = rep if isinstance(rep, tuple) else (rep, 1)
        if contents.count(old) != expected:
            raise SystemExit(f"Source view mismatch in {source.name}: expected {expected} hits for {old[:60]!r}, got {contents.count(old)}")
        contents = contents.replace(old, new)
    dst = OUT / source.name
    dst.write_text(prefix + contents, encoding="utf-8")
    return dst


smmu = UPSTREAM / "kits/ArmSmmu4K"
fw_kit = UPSTREAM / "kits/AdrenoFirmware"
pm4 = UPSTREAM / "kits/AdrenoPM4"
adreno = UPSTREAM / "drivers/Adreno740"



smmu_prog = smmu / "ArmSmmu4KProgram.c"

board_loader = compile_source_view(GPU27 / "ShengGmu.c", {
    "if(now-start>=10000)return ShengGmuTimeout;":
        "if(now-start>=SHENG_GMU_STARTUP_TIMEOUT_US)return ShengGmuTimeout;",
})

board_hfi = compile_source_view(fw_kit / "AdrenoHfi.c", {
    "        if(packet[2]) {*error=packet[2];return poison(h,AdrenoHfiFirmwareError);}":
        """        if ((h->pending_header & 255u) == 12u) {
            if (count < 4 || ((header >> 16) & 3u) != 1u ||
                ((packet[1] ^ h->pending_header) & ~(1u << 19)))
                return poison(h, AdrenoHfiCorrupt);
            *error = packet[3];
            payload[0] = packet[2];
            *payload_words = 1;
            complete(); v[10] = (read + padded) & (WORDS - 1); publish();
            h->pending_header = 0;
            return *error ? AdrenoHfiFirmwareError : AdrenoHfiSuccess;
        }
        if(packet[2]) {*error=packet[2];return poison(h,AdrenoHfiFirmwareError);}""",
    "m[1]!=168": "m[1]!=PAD_HFI_TABLE_DWORDS",
    "h->iova+(q+1)*4096": "h->iova+PAD_HFI_RING_DWORD_OFFSET*4+q*4096",
    "v[2]!=(0xa00|q)": "v[2]!=PAD_HFI_QUEUE_TYPE(q)",
    "*data=m+(q+1)*WORDS": "*data=m+PAD_HFI_RING_DWORD_OFFSET+q*WORDS",
    "shared[1]=168": "shared[1]=PAD_HFI_TABLE_DWORDS",
    "v[1]=(uint32_t)iova+(q+1)*4096": "v[1]=(uint32_t)iova+PAD_HFI_RING_DWORD_OFFSET*4+q*4096",
    "v[2]=0xa00|q": "v[2]=PAD_HFI_QUEUE_TYPE(q)",
    "        v[6]=1;v[7]=1;v[8]=1;\n": "",
    "if(read==write) {v[8]=1;publish();return AdrenoHfiEmpty;}": "if(read==write)return AdrenoHfiEmpty;",
    "(packet[1]>>20)==(h->pending_header>>20)":
        "((header>>16)&15)==1 && (packet[1]&~(1u<<19))==(h->pending_header&~(1u<<19))",
}, '#include "PadA750HfiSource.h"\n')

gpu_ctx = compile_source_view(adreno / "NativeAdrenoGpuContext.cpp", {
    '#include "AdrenoPM4.h"':
        '#include "AdrenoPM4.h"\nstatic constexpr unsigned kPadGpuKernelBufferCount = 5;',
    "static const uint64_t kIovas[GpuBufferCount]={GpuSqeIova,GpuRingIova,GpuMemptrsIova,GpuPwrupIova,GpuScratchIova,\n"
    "    GpuPreemptRecordIova,GpuPreemptRecord1Iova,GpuPreemptSmmuIova,GpuPreemptSmmu1Iova,GpuRing1Iova,GpuMemptrs1Iova};":
        "static const uint64_t kIovas[kPadGpuKernelBufferCount] =\n"
        "    {GpuSqeIova, GpuRingIova, GpuMemptrsIova, GpuPwrupIova, GpuScratchIova};",
    "static const size_t kBytes[GpuBufferCount]={GpuSqeBytes,GpuRingBytes,GpuPageBytes,GpuPageBytes,GpuPageBytes,\n"
    "    GpuPreemptRecordBytes,GpuPreemptRecordBytes,GpuPageBytes,GpuPageBytes,GpuRingBytes,GpuPageBytes};":
        "static const size_t kBytes[kPadGpuKernelBufferCount] =\n"
        "    {0x15000, GpuRingBytes, GpuPageBytes, GpuPageBytes, GpuPageBytes};",
    "input_bits_=NativeAdrenoSmmuInputBits(report->id2);":
        "input_bits_ = NativeAdrenoSmmuInputBits(report->id2);\n        if (input_bits_ > 39) input_bits_ = 39;",
    "unsigned i=0;!status && i<GpuBufferCount;++i":
        ("unsigned i = 0; !status && i < kPadGpuKernelBufferCount; ++i", 3),
    "if(!status)status=buffers_[i].declareSynchronized();":
        "if (!status) status = buffers_[i].declareSynchronized();\n"
        "        if (!status && i > 0 && i < 5) status = buffers_[i].makeWriteCombined();",
    "status=vm_.map(&buffers_[i],0,kIovas[i],i?3u:5u,0,2,&handles_[i]);":
        "status = vm_.map(&buffers_[i], 0, kIovas[i], i == 0 ? 5u : 3u, 0, 2, &handles_[i]);",
    "status=p->vm_.map(&buffers_[i],0,kIovas[i],i?3u:5u,0,2,&p->handles_[i]);":
        "status = p->vm_.map(&buffers_[i], 0, kIovas[i], i == 0 ? 5u : 3u, 0, 2, &p->handles_[i]);",
    "        report->image=p->readback;":
        "        report->image = p->readback;\n"
        "        if (!status) {\n"
        "            constexpr uint32_t kStockActlr = 0x32b;\n"
        "            const size_t offset = p->context_offset + 4;\n"
        "            uint32_t actual = 0;\n"
        "            ArmSmmu4KProgramResult invalidated{};\n"
        "            if (io->write32(io->cookie, offset, kStockActlr) || io->barrier(io->cookie) ||\n"
        "                io->read32(io->cookie, offset, &actual) || actual != kStockActlr ||\n"
        "                ArmSmmu4KInvalidateAllOwnedContext(io, bank, smmu_.configHandle(), 1000, &invalidated))\n"
        "                status = kIOReturnIOError;\n"
        "        }",
    "for(unsigned i=0;i<GpuBufferCount;++i) {":
        "for (unsigned i = 0; i < kPadGpuKernelBufferCount; ++i) {",
})

# Embed the 3 binary firmware blobs (GMU, SQE, ZAP) from user-extracted K80 firmware dir.
fw_asm = OUT / "ZornA750Firmware.S"
asm_lines = [".section __DATA,__const", ".p2align 3"]
for sym, fname in (
    ("pad_a750_gmu_image", "gmu_gen70900.bin"),
    ("pad_a750_sqe_image", "gen70900_sqe.fw"),
    ("pad_a750_zap_image", "gen70900_zap.mbn"),
):
    p = fw_dir / fname
    asm_lines += [
        f".globl _{sym}", f"_{sym}:", f".incbin {json.dumps(str(p))}", f"L{sym}_end:", ".p2align 3",
        f".globl _{sym}_size", f"_{sym}_size:", f".quad L{sym}_end - _{sym}",
    ]
fw_asm.write_text("\n".join(asm_lines) + "\n", encoding="utf-8")

# Build object list
c_sources = [
    smmu / "ArmSmmu4K.c", smmu / "ArmSmmu4KContext.c", smmu / "ArmSmmu4KMmio.c",
    smmu / "ArmSmmu4KStreams.c", smmu / "ArmSmmu4KLive.c", smmu_prog,
    board_loader, GPU27 / "ShengGmuCommandDb.c", GPU27 / "ShengGmuVotes.c", GPU27 / "QcomRpmh.c",
    board_hfi, fw_kit / "AdrenoFirmware.c", fw_kit / "AdrenoHfiStartup.c", fw_kit / "AdrenoHfiVotes.c",
    pm4 / "AdrenoPM4.c",
]
cpp_sources = [
    adreno / "NativeAdrenoSha256.cpp", adreno / "NativeAdrenoCpInit.cpp",
    adreno / "NativeAdrenoRing.cpp", adreno / "NativeAdrenoPreempt.cpp",
    adreno / "NativeAdrenoPwrup.cpp", adreno / "NativeAdrenoTimer.cpp",
    adreno / "NativeAdrenoPublish.cpp", adreno / "NativeAdrenoUserClient.cpp",
    adreno / "NativeAdrenoCpu.cpp", adreno / "NativeAdrenoMemory.cpp",
    adreno / "NativeAdrenoPool.cpp", adreno / "NativeAdrenoSmmuMemory.cpp",
    adreno / "NativeAdrenoSmmuContext.cpp", adreno / "NativeAdrenoVm.cpp", adreno / "NativeAdrenoSubmit.cpp", gpu_ctx,
    GPU27 / "ZornGpu27Accelerator.cpp", GPU27 / "ZornGpu27Entry.cpp",
]

kernel_obj = ROOT / "build/xnu/ios-obj/DEVELOPMENT_ARM64_BCM2837"
recipes = {
    ".c": json.loads((kernel_obj / "bsd/DEVELOPMENT/bsd_init.o.json").read_text().strip().rstrip(",")),
    ".cpp": json.loads((kernel_obj / "iokit/DEVELOPMENT/IOPlatformExpert.cpo.json").read_text().strip().rstrip(",")),
}
inc_flags = [
    "-DXNU_PAD_A750_GMU_DMA=1", "-DXNU_PAD_A750_GMU_FIRMWARE=1",
    "-DXNU_PAD_A750_CLIENT_VM=1", "-DXNU_PAD_A750_GRAPHICS=1",
    "-I", str(OUT), "-I", str(GPU27),
    "-I", str(smmu), "-I", str(fw_kit), "-I", str(pm4), "-I", str(adreno),
    "-I", str(ROOT / ".cache/xnu-work/osfmk"),
]


def compile_one(src: Path) -> Path:
    rec = recipes[src.suffix]
    dst = OUT / (src.stem + ".o")
    cmd, args, i = [], rec["arguments"], 0
    while i < len(args):
        v = args[i]
        if v == rec["file"]:
            cmd.append(str(src))
        elif v == "-o":
            cmd += ["-o", str(dst)]
            i += 1
        elif v in ("-MF", "-MT", "-MQ", "-MJ"):
            i += 1
        elif v in ("-MD", "-MMD", "-MP"):
            pass
        elif v == "-Xclang" and i + 1 < len(args) and args[i + 1].startswith("-W"):
            i += 1
        elif not v.startswith("-W"):
            cmd.append(v)
        i += 1
    cmd += [
        "-Os", "-Wno-unused-parameter", "-Wno-unused-function", "-Wno-unused-variable",
        "-Wno-c99-designator", "-Wno-reorder-init-list", "-Wno-deprecated-enum-enum-conversion",
        "-Wno-unnecessary-virtual-specifier", "-Wno-sign-conversion", "-Wno-implicit-int-conversion",
        "-mgeneral-regs-only", *inc_flags,
    ]
    subprocess.run(cmd, cwd=rec["directory"], check=True)
    return dst


with concurrent.futures.ThreadPoolExecutor(max_workers=min(8, os.cpu_count() or 4)) as pool:
    objects = list(pool.map(compile_one, c_sources + cpp_sources))

fw_obj = OUT / "ZornA750Firmware.o"
ios_sdk = subprocess.check_output(["xcrun", "--sdk", "iphoneos", "--show-sdk-path"], text=True).strip()
subprocess.run(["xcrun", "clang", "-arch", "arm64e", "-mkernel", "-isysroot", ios_sdk, "-c", str(fw_asm), "-o", str(fw_obj)], check=True)
objects.append(fw_obj)

# Remove ZornGpu27Accelerator.o from early __mod_init_func so it initializes after IOGPUFamily loads.
llvm_bin = Path(subprocess.check_output(["brew", "--prefix", "llvm"], text=True).strip()) / "bin"
accel_o = OUT / "ZornGpu27Accelerator.o"
accel_late = OUT / "ZornGpu27Accelerator.late.o"
subprocess.run([
    str(llvm_bin / "llvm-objcopy"), "--remove-section=__DATA,__mod_init_func",
    "--globalize-symbol=__GLOBAL__sub_I_ZornGpu27Accelerator.cpp",
    str(accel_o), str(accel_late),
], check=True)
objects = [accel_late if o == accel_o else o for o in objects]

archive = OUT / "libZornGpu27.a"
archive.unlink(missing_ok=True)
subprocess.run(["xcrun", "ar", "rcs", str(archive), *(str(o) for o in objects)], check=True)
print(f"ZornGpu27: built {len(objects)} objects -> {archive} ({archive.stat().st_size} B)")
