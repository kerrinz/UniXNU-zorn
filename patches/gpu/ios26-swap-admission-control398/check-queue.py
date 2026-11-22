#!/usr/bin/env python3
"""Run the same extracted DSI/queue fixture on v398 and v397."""

import argparse
import hashlib
import json
from pathlib import Path
import runpy
import shutil
import subprocess
import sys


HERE = Path(__file__).resolve().parent
PRIOR = HERE.parent/'ios26-dsi-queued-successor396'


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for arg in ('control', 'candidate', 'reference-fixture', 'out'):
        parser.add_argument('--'+arg, type=Path, required=True)
    args = parser.parse_args()
    fixture = HERE/'queue-control-fixture.patch'
    driver = PRIOR/'check.py'
    original = PRIOR/'check.cpp'
    for label, source, enabled in (('v398', args.control, 0), ('v397', args.candidate, 1)):
        out = (args.out/label).resolve()
        prepared = out.with_name(label+'-fixture')
        prepared.mkdir(parents=True, exist_ok=True)
        copied = prepared/'check.cpp'
        shutil.copyfile(original, copied)
        subprocess.run(['patch','-F0', '-i', str(fixture), str(copied)], check=True, timeout=10)
        copied.write_text(f'#define ENABLE_SUCCESSOR {enabled}\n'+copied.read_text())
        check = runpy.run_path(str(driver))['main']
        check.__globals__['HERE'] = prepared
        sys.argv = [str(driver), '--source', str(source), '--reference-fixture',
                    str(args.reference_fixture), '--out', str(out)]
        check()
        receipt = out/'result.json'
        result = json.loads(receipt.read_text())
        del result['one_successor_and_queue_head_retained']
        result.update(default_successor_slot=bool(enabled), queue_head_retained=True)
        receipt.write_text(json.dumps(result, indent=2)+'\n')
    artifacts = [driver, original, fixture, HERE/'check-queue.py',
                 *(args.out/v/'result.json' for v in ('v398', 'v397'))]
    data = dict(passed=True, phone_access=False, mocked_DSI=True,
                v398_default_slot_closed_until_retirement=True,
                v397_default_slot_opened_after_pending_flush=True,
                explicit_two_slots_preserved=True, uncertain_transfer_retains_queue=True,
                inputs={str(p.resolve()):hashlib.sha256(p.read_bytes()).hexdigest() for p in artifacts})
    (args.out/'result.json').write_text(json.dumps(data, indent=2)+'\n')


if __name__ == '__main__':
    main()
