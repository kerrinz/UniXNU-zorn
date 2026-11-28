#!/usr/bin/env python3
"""Reject mismatched logging-root ancestry using the real package entry point."""
import argparse
import copy
import hashlib
import json
from pathlib import Path
import subprocess


def pin(path):
    return dict(path=str(path), sha256=hashlib.sha256(path.read_bytes()).hexdigest(),
                bytes=path.stat().st_size)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--build-input', type=Path, required=True)
    parser.add_argument('--out', type=Path, required=True)
    args = parser.parse_args()
    inputs = json.loads(args.build_input.read_text())
    command, = [c for c in inputs['commands'] if any(x.endswith('/pack-trial.py') for x in c)]
    trial = Path(command[command.index('--trial') + 1])
    # A valid full package is the positive control. Never invoke device tools.
    review = json.loads((trial / 'package-review.json').read_text())
    assert review['stock_launchd_cache_development']['cache_source']
    link = json.loads((trial / 'offline.json').read_text())
    overlay = json.loads(Path(link['root_overlay']['path']).read_text())
    composition = json.loads(Path(overlay['composition']['path']).read_text())
    out = args.out.resolve()
    out.mkdir()
    results = []
    for case in ('parent-identity', 'candidate-identity', 'cache-readback', 'privacy-change'):
        destination = out / case
        destination.mkdir()
        child, pages, candidate = map(copy.deepcopy, (composition, overlay, link))
        if case == 'parent-identity':
            child['previous']['sha256'] = '0' * 64
        elif case == 'candidate-identity':
            child['candidate']['sha256'] = '0' * 64
        elif case == 'cache-readback':
            child['protected_files']['System/Library/xpc/launchd.plist']['sha256'] = '0' * 64
        else:
            child['privacy_unchanged'] = False
        path = destination / 'composition.json'
        path.write_text(json.dumps(child))
        pages['composition'] = pin(path)
        path = destination / 'pages.json'
        path.write_text(json.dumps(pages))
        candidate['root_overlay'] = pin(path)
        (destination / 'offline.json').write_text(json.dumps(candidate))
        argv = list(command)
        argv[argv.index('--trial') + 1] = str(destination)
        result = subprocess.run(argv, capture_output=True, text=True, timeout=180)
        (destination / 'command.json').write_text(json.dumps(argv, indent=2) + '\n')
        (destination / 'stdout.log').write_text(result.stdout)
        (destination / 'stderr.log').write_text(result.stderr)
        expected = ('Native logging root changed the original cache or signature' if case == 'cache-readback'
                    else 'Native logging root must preserve the exact verified cache parent')
        assert result.returncode and expected in result.stderr, case
        assert not (destination / 'package-review.json').exists(), case
        results.append(dict(case=case, rejected=True, reason=expected))
    (out / 'result.json').write_text(json.dumps(dict(passed=True, positive=pin(trial / 'package-review.json'),
        checker=pin(Path(__file__).resolve()), negative=results, phone_access=False), indent=2) + '\n')
    print('PASS exact package and four rejected native logging root mismatches')


if __name__ == '__main__':
    main()
