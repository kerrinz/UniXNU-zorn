#!/usr/bin/env python3
"""Compare exact-source flat span stores with the same row-cache policy in both builds."""

import argparse
import hashlib
import json
from pathlib import Path
import subprocess
import sys
from tempfile import TemporaryDirectory


HERE = Path(__file__).resolve().parent


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--previous', type=Path, required=True)
    parser.add_argument('--source', type=Path, required=True)
    parser.add_argument('--out', type=Path, required=True)
    args = parser.parse_args()
    args.out.parent.mkdir(parents=True, exist_ok=True)
    harness = HERE.with_name('ios26-flat-prefix389')
    driver = (harness/'check.py').read_text()
    fixture = (harness/'check.cpp.in').read_text()
    sample = (HERE.with_name('ios26-filtered-row-reuse405')/'repeated-rows.inc').read_text()
    sample += (HERE.with_name('ios26-vertical-pixel-pairs416')/'pair-check.inc').read_text()
    sample += (HERE/'span-check.inc').read_text()
    edits = {
        '#include <random>': '#include <random>\n#include <thread>',
        'double median(': sample+'\ndouble median(',
        'before_scratch(SourceWidth), after_scratch(SourceWidth)':
            'before_scratch(SourceWidth + PanelWidth), after_scratch(SourceWidth + PanelWidth)',
        'const auto candidate_job = makeJob': 'auto candidate_job = makeJob',
        'const auto original_job = makeJob': 'auto original_job = makeJob',
        '    checkPrefixBoundary();': '    original_job.repeatRowOffset = candidate_job.repeatRowOffset = SourceWidth;\n'
                                     '    checkPrefixBoundary();\n    checkRepeatedRows();\n    checkPixelPairs();\n    checkFlatSpans();',
    }
    for old, new in edits.items():
        assert fixture.count(old) == 1, old
        fixture = fixture.replace(old,new)
    with TemporaryDirectory(prefix='zorn-filtered-row-test-') as tmp:
        temporary = Path(tmp)
        (temporary/'check.cpp.in').write_text(fixture)
        driver_edits = {
            'HERE = Path(__file__).resolve().parent': f'HERE = Path({str(harness)!r})',
            "fixture = (HERE / 'check.cpp.in').read_text()": f'fixture = Path({str(temporary/"check.cpp.in")!r}).read_text()',
            "'-mno-implicit-float',": "'-mno-implicit-float', '-fno-strict-aliasing',",
            'v388_ms=float(before), v389_ms=float(after)': 'v416_ms=float(before), v417_ms=float(after)',
        }
        for old, new in driver_edits.items():
            assert driver.count(old) == 1, old
            driver = driver.replace(old,new)
        script = temporary/'check.py'
        script.write_text(driver)
        subprocess.run([sys.executable,'-B',str(script),'--previous',str(args.previous),
                        '--source',str(args.source),'--out',str(args.out)],check=True)
    record = args.out/'result.json'
    result = json.loads(record.read_text())
    result.update(checked_concurrent_crops=256, full_weight_and_alignment_pairs_checked=True, checked_small_scratch_fallback=True, checked_flat_span_guards_and_alignment=True,
                  reused_harness_sha256=hashlib.sha256((harness/'check.py').read_bytes()).hexdigest(),
                  fixture_sha256=hashlib.sha256(fixture.encode()).hexdigest())
    record.write_text(json.dumps(result,indent=2,sort_keys=True)+'\n')


if __name__ == '__main__':
    main()
