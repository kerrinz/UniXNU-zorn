#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause-Patent
"""Exercise the package ADT with stale properties and no WLAN node."""
from pathlib import Path
import runpy
import struct

package = runpy.run_path(str(Path(__file__).resolve().parents[1] / "scripts/package-zorn-ios27-boot.py"))
mac = package["derive_bt_mac"]("1")
assert len(mac) == 6 and mac[0] & 3 == 2
assert mac != package["derive_wifi_mac"]("1")
assert mac == package["derive_bt_mac"]("0000000000000001")
stale = ([("name", b"bluetooth\0"), ("transport-speed", b"bad")], [])
tree = ([], [([("name", b"chosen\0"), ("mac-address-bluetooth0", b"bad")], []),
             ([("name", b"arm-io\0")], [stale, stale])])
for enabled in (True, True, False, True):
    package["configure_bluetooth"](tree, mac if enabled else None)
    data = package["serialize_adt"](tree)
    tree, end = package["parse_adt"](data)
    assert end == len(data)
    chosen, arm = tree[1]
    assert dict(chosen[0]).get("mac-address-bluetooth0") == (mac if enabled else None)
    assert len(arm[1]) == int(enabled)
    if enabled:
        props = dict(arm[1][0][0])
        assert props["compatible"] == b"qcom,wcn7850-bt\0"
        assert props["local-mac-address"] == mac
        assert props["transport"] == props["transport-encoding"] == struct.pack("<I", 1)
        assert props["speed"] == props["transport-speed"] == struct.pack("<I", 3200000)
print("PASS zorn-bt27 ADT")
