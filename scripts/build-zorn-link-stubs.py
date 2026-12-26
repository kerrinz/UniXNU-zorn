#!/usr/bin/env python3
"""Define symbols the development kernel references before zorn has those drivers.

Without the display profile, native_legacy_display_probe has an empty
development-only definition. With GopFramebuffer selected, this archive has
no display symbol: the qualified real archive supplies both lifecycle hooks.
On arm64e (iPadOS 27 Milestone 1), also provide weak stubs for optional
ArmCpu weak-import hooks until the real display and GPU drivers are enabled.
"""
import os
import subprocess
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
OUT = ROOT / "build/zorn-stubs"
OUT.mkdir(parents=True, exist_ok=True)
source = OUT / "link-stubs.c"
arch = os.environ.get("UNIXNU_XNU_ARCH", "arm64")
ios_version = os.environ.get("UNIXNU_IOS_VERSION", "17.0")
display_enabled = "CONFIG_XNU_NATIVE_LEGACY_DISPLAY=y" in (ROOT.parent / ".config").read_text().splitlines()

parts = []
if arch == "arm64e":
    # Non-weak stubs avoid emitting arm64e weak-def-coalesce chained fixup imports,
    # which XnuPrelink refuses. Drop the ArmCpu stubs once real display/GPU drivers are linked.
    # unixnu_kernel_stack_shift (15 = 32 KiB alignment) is required by XnuPrelink's
    # fileset-24A446-symbols.json reviewed site for AppleMobileFileIntegrity.
    parts.append(
        "#include <stdbool.h>\n"
        "#include <stdint.h>\n"
        "const int unixnu_kernel_stack_shift = 15;\n"
        "volatile uint32_t sheng_system_sleeping = 0;\n"
        "volatile uint32_t native_external_display_active = 0;\n"
        "bool sheng_sched_has_active_gpu_render(void) { return false; }\n"
    )
    if not display_enabled:
        parts.append("volatile uint32_t native_legacy_panel_off = 0;\n")
if display_enabled:
    parts.append("/* Real display archive supplies its initialization hooks. */\n")
else:
    parts.append("void native_legacy_display_probe(void) {}\n")
source.write_text("".join(parts))

obj = OUT / "link-stubs.o"
sdk = subprocess.check_output(["xcrun", "--sdk", "iphoneos", "--show-sdk-path"], text=True).strip()
subprocess.run(
    ["xcrun", "--sdk", "iphoneos", "clang", "-target", f"{arch}-apple-ios{ios_version}",
     "-isysroot", sdk, "-mkernel", "-ffreestanding", "-fno-builtin", "-c",
     str(source), "-o", str(obj)],
    check=True,
)
archive = OUT / "libZornLinkStubs.a"
archive.unlink(missing_ok=True)
subprocess.run(["xcrun", "ar", "rcs", str(archive), str(obj)], check=True)
print(archive)
