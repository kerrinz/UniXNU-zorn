#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause-Patent
"""Build a PNG wallpaper overlay for iOS 27.0.1 (24A446 / v57ap) Marble-One-V57.

PosterBoard's animated Marble-V57 wallpaper ships HEIC image layers inside its
wallpaper.ca bundle, which ImageIO cannot decode without a hardware HEVC
decoder. This tool copies index.xml and assetManifest.caml, converts every
referenced .HEIC asset to PNG via macOS sips, and rewrites main.caml so all
image references point to the converted PNG files.
"""
from __future__ import annotations

import argparse
import re
import subprocess
import sys
from pathlib import Path

MARBLE_ONE_CA = (
    "Library/Wallpaper/Collections/Marble-V57.wallpaperCollection/"
    "Wallpapers/7920.Marble-One-V57.wallpaper/wallpaper.ca"
)


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("os_root", type=Path, help="Mounted iOS 27.0.1 (v57ap) OS volume")
    parser.add_argument("output_dir", type=Path, help="Output directory for PNG wallpaper overlay")
    parser.add_argument("--max-edge", type=int, default=1600,
                        help="Maximum PNG pixel dimension passed to sips -Z (0 keeps original size)")
    args = parser.parse_args()

    source = args.os_root.resolve() / MARBLE_ONE_CA
    output = args.output_dir.resolve()
    if not (source / "main.caml").is_file():
        sys.exit(f"No Marble-One-V57 wallpaper.ca at {source}")
    if output.exists():
        sys.exit(f"Refuse to overwrite existing output directory: {output}")

    assets_dir = source / "assets"
    heic_files = sorted(assets_dir.glob("*.HEIC")) + sorted(assets_dir.glob("*.heic"))
    # Deduplicate on case-insensitive filesystems.
    seen = set()
    unique_heic = []
    for p in heic_files:
        key = p.name.lower()
        if key not in seen:
            seen.add(key)
            unique_heic.append(p)
    if not unique_heic:
        sys.exit(f"No HEIC assets found in {assets_dir}")

    output.mkdir(parents=True)
    for name in ("index.xml", "assetManifest.caml"):
        (output / name).write_bytes((source / name).read_bytes())

    main_caml = (source / "main.caml").read_text(encoding="utf-8")
    for heic in unique_heic:
        stem = heic.stem
        png_name = f"{stem}.png"
        enc_stem = stem.replace(" ", "%20")
        size_args = ["-Z", str(args.max_edge)] if args.max_edge > 0 else []
        subprocess.run(
            ["sips", *size_args, "-s", "format", "png", str(heic), "--out", str(output / png_name)],
            check=True,
            stdout=subprocess.DEVNULL,
        )
        for ext in (".HEIC", ".heic"):
            main_caml = main_caml.replace(f'"/assets/{enc_stem}{ext}"', f'"/{png_name}"')
            main_caml = main_caml.replace(f'"assets/{enc_stem}{ext}"', f'"{png_name}"')
            main_caml = main_caml.replace(f'"{enc_stem}{ext}"', f'"{png_name}"')
            if enc_stem != stem:
                main_caml = main_caml.replace(f'"/assets/{stem}{ext}"', f'"/{png_name}"')
                main_caml = main_caml.replace(f'"assets/{stem}{ext}"', f'"{png_name}"')
                main_caml = main_caml.replace(f'"{stem}{ext}"', f'"{png_name}"')

    leftover = re.findall(r'[^"\']*\.heic', main_caml, flags=re.IGNORECASE)
    if leftover:
        sys.exit(f"main.caml still references HEIC assets: {sorted(set(leftover))}")

    (output / "main.caml").write_text(main_caml, encoding="utf-8")
    for path in sorted(output.iterdir()):
        print(f"{path.stat().st_size:>10} {path.name}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
