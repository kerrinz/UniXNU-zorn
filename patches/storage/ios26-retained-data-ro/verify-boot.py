#!/usr/bin/env python3
"""Validate the v573 retained Data CRC and bounded TWRP round trip."""
import argparse
import hashlib
import json
import re
from pathlib import Path

ROLES = ("Data", "Data_metadata", "before", "after", "root_before", "root_after", "root_first_page")
FIELD = re.compile(rb",ds573=([0-9a-f]{8}(?:/[0-9a-f]{8}){3})(?=,|$)")


def read(path):
    return json.loads(path.read_text())


def verify(trial):
    scope = trial.parent
    review = read(scope / "boot-review.json")
    protocol = read(scope / "data-read-protocol.json")
    result = read(trial / "run.json")
    tag = review["boot_tag"]
    thermal = read(scope / "recovery-thermal-before.json")
    if (tag != protocol["boot_tag"] or
            hashlib.sha256((scope / "boot-review.json").read_bytes()).hexdigest() != protocol["boot_review_sha256"] or
            result["scope"] != protocol["scope"] or result["boot_attempts"] != 1 or
            result["adb_server_port"] != 5037 or thermal["recovery"]["family"] != "TWRP" or
            result["recovery_identity_after"]["family"] != "TWRP" or
            not 0 < result["recovery_observed_seconds"] < review["trial_limits"]["host_recovery_timeout_seconds"]):
        raise ValueError("The run identity or bounded TWRP round trip differs")
    for role in ROLES:
        before = (trial / f"before-{role}.bin").read_bytes()
        if not before or before != (trial / f"after-{role}.bin").read_bytes():
            raise ValueError(f"Protected window changed: {role}")
    serial = read(trial / "serial-receipt.json")
    if serial["boot_tag"] != tag or not serial["ended"] or serial["errors"]:
        raise ValueError("Serial receiver evidence is incomplete")
    raw = (trial / "cdc.raw").read_bytes()
    prefix = b"K80 GPU PROGRESS " + tag.encode() + b" "
    rows = [line for line in raw.split(b"\r\n") if line.startswith(prefix)]
    observed = [match[1].decode() for line in rows if (match := FIELD.search(line))]
    expected = protocol["expected_cdc"].removeprefix("ds573=")
    if not observed or set(observed) != {expected}:
        raise ValueError(f"Unexpected Data readback statuses or CRC: {set(observed)}")
    return dict(boot_tag=tag, scope=result["scope"], recovery_seconds=result["recovery_observed_seconds"],
                protected_pairs=len(ROLES), cdc_samples=len(observed), cdc_data_status_and_crc=expected,
                cdc_local_path=str(trial / "cdc.raw"), cdc_sha256=hashlib.sha256(raw).hexdigest(),
                scope_of_evidence="Native GPT and UFS reads of existing Data metadata and the APFS superblock")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("trial", type=Path)
    print(json.dumps(verify(parser.parse_args().trial), indent=2))
