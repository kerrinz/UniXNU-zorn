#!/usr/bin/env python3
"""Extract pinned original Apple trust modules from a local IPSW."""
import argparse
import hashlib
import json
import plistlib
import struct
import zipfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
EXPECTED = {
    "StaticTrustCache": "da88460e6e513438d5307e5c526f76497a74754476a24da29f239f0c90120fc2",
    "Cryptex1,SystemTrustCache": "d121ba89167e03aafd00fa687c30cd8ebc4ccafd10c1408adb2ba3de12403651",
}
BUNDLE = "7416ca4f8377146626bb284e2133c76bee6cb4e3ee0af5d648b186235a7323a7"
IOS26_EXPECTED = {
    "StaticTrustCache": "6ec2021007f60e16473e377876ba9cb8a0d55e929abe8123ffa89b20391cb99b",
}
IOS26_BUNDLE = "8fd4ebf72a1c7517f6f324feb45a665a49ec79be6c733ce1e01f6d27e2983a91"


def der(data, at):
    if at + 2 > len(data):
        raise ValueError("truncated DER header")
    tag, size = data[at:at + 2]
    at += 2
    if size & 128:
        count = size & 127
        if not 0 < count <= 4 or at + count > len(data):
            raise ValueError("invalid DER length")
        size = int.from_bytes(data[at:at + count], "big")
        at += count
    if at + size > len(data):
        raise ValueError("DER value exceeds input")
    return tag, data[at:at + size], at + size


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--ios26", action="store_true", help="use the iPhone18,1 23G90 static module")
    parser.add_argument("--ipsw", type=Path)
    parser.add_argument("--output", type=Path)
    args = parser.parse_args()
    if args.ios26:
        build, device = "23G90", "v53ap"
        expected_modules, bundle_sha = IOS26_EXPECTED, IOS26_BUNDLE
        default_ipsw = "iPhone18,1_26.6.2_23G90_Restore.ipsw"
        default_output = "out/zorn/original-trustcache-23g90"
        bundle_name = "original-static-23g90.bundle"
    else:
        build, device = "21H461", "j120ap"
        expected_modules, bundle_sha = EXPECTED, BUNDLE
        default_ipsw = "iPad_Pro_HFR_17.7.11_21H461_Restore.ipsw"
        default_output = "out/zorn/original-trustcache"
        bundle_name = "original-static-system.bundle"
    modules, provenance = [], []
    with zipfile.ZipFile(args.ipsw or ROOT / default_ipsw) as archive:
        manifest = plistlib.loads(archive.read("BuildManifest.plist"))
        identities = [i for i in manifest["BuildIdentities"] if i["Info"]["DeviceClass"] == device
                      and (not args.ios26 or i["Info"]["Variant"] in
                           ("Customer Erase Install (IPSW)", "Customer Upgrade Install (IPSW)"))]
        if manifest["ProductBuildVersion"] != build or len(identities) != 2:
            raise ValueError(f"require the two original {build} {device} restore identities")
        for component, expected in expected_modules.items():
            member = identities[0]["Manifest"][component]["Info"]["Path"]
            original = archive.read(member)
            digest = hashlib.sha384(original).digest()
            if any(i["Manifest"][component]["Digest"] != digest for i in identities):
                raise ValueError(f"BuildManifest digest mismatch: {component}")
            tag, sequence, end = der(original, 0)
            fields, at = [], 0
            while at < len(sequence):
                kind, value, at = der(sequence, at)
                fields.append((kind, value))
            if (tag != 0x30 or end != len(original) or
                    [kind for kind, _ in fields] != [0x16, 0x16, 0x16, 4] or fields[0][1] != b"IM4P"):
                raise ValueError("unexpected original trust cache IM4P")
            module = fields[3][1]
            if hashlib.sha256(module).hexdigest() != expected:
                raise ValueError(f"original module pin mismatch: {component}")
            if len(module) < 24:
                raise ValueError("truncated trust module")
            count = struct.unpack_from("<I", module, 20)[0]
            if struct.unpack_from("<I", module)[0] != 2 or len(module) != 24 + count * 24:
                raise ValueError("invalid version-2 trust module")
            modules.append(module)
            provenance.append({"component": component, "member": member, "entries": count,
                               "sha256": expected, "manifest_sha384": digest.hex()})
    offset = 4 * (1 + len(modules))
    offsets = []
    for module in modules:
        offsets.append(offset)
        offset += len(module)
    bundle = struct.pack("<" + "I" * (1 + len(offsets)), len(offsets), *offsets) + b"".join(modules)
    if hashlib.sha256(bundle).hexdigest() != bundle_sha:
        raise ValueError("original bundle pin mismatch")
    output = args.output or ROOT / default_output
    output.mkdir(parents=True, exist_ok=True)
    (output / bundle_name).write_bytes(bundle)
    (output / "inputs.json").write_text(json.dumps({"modules": provenance,
        "bundle_sha256": bundle_sha, "original_modules_modified": False}, indent=2) + "\n")
    print(f"original bundle {len(bundle)} bytes, sha256 {bundle_sha}")


if __name__ == "__main__":
    main()
