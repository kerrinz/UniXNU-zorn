"""Recheck the v572 attended interval against its archived CDC and Recovery files."""
import hashlib
import json
import re
import sys
from pathlib import Path

def verify(trial, record):
    raw = (trial / "cdc.raw").read_bytes()
    if hashlib.sha256(raw).hexdigest() != record["raw"]["sha256"]:
        raise ValueError("CDC archive digest differs")
    if b"K80 GPU PROGRESS " + record["tag"].encode() + b" " not in raw:
        raise ValueError("Boot identity differs")
    samples = re.findall(rb"K80 CADS571 (\d+) ([0-9a-f]+) (\d+) (\d+) (\d+) (\d+) (\d+)\r\n", raw)
    window = record["full_capture"]["cue_window"]
    last = None
    count = 0
    for expected, (seq, config, begin, end, scans, mdp, copies) in enumerate(samples):
        begin, end = int(begin), int(end)
        if int(seq) != expected or config != b"80000002" or not 990000 <= end - begin <= 1500000:
            raise ValueError(f"Invalid 2-TE window at {expected}")
        if begin < window["begin"]:
            continue
        if last is None and begin != window["begin"]:
            raise ValueError("First operation window differs")
        if last is not None and not 0 <= begin - last <= window["max_gap_us"]:
            raise ValueError("Operation coverage gap")
        if int(scans) not in (60, 61):
            raise ValueError("Scan count differs")
        last = end
        count += 1
    if last != window["end"] or count != window["samples"] or last - window["begin"] <= 300000000:
        raise ValueError("Incomplete attended interval")
    run = json.loads((trial / "run.json").read_text())
    if run["scope"] != record["scope"] or run["boot_attempts"] != 1 or run["recovery_identity_after"]["family"] != "TWRP":
        raise ValueError("Recovery receipt differs")
    for name in ("Data", "Data_metadata", "before", "after", "root_before", "root_after", "root_first_page"):
        before = (trial / f"before-{name}.bin").read_bytes()
        if not before or before != (trial / f"after-{name}.bin").read_bytes():
            raise ValueError(f"Protected window differs: {name}")
    print(f"v572: {count} observed windows, {(last-window['begin'])/1e6:.6f} seconds, TWRP, seven protected windows")

if __name__ == "__main__":
    record_path = Path(__file__).resolve().parents[3] / "docs/evidence/k80-gpu-v572-manual-end-device-2026-11-22.json"
    verify(Path(sys.argv[1]), json.loads(record_path.read_text()))
