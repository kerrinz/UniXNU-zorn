#!/usr/bin/env python3
"""Check 1-TE completion sampling with the retained native DSI fixture."""

import argparse
import hashlib
import json
from pathlib import Path
import runpy
import subprocess


HERE = Path(__file__).resolve().parent
REPO = HERE.parents[2]


def pin(path):
    return dict(path=str(path), sha256=hashlib.sha256(path.read_bytes()).hexdigest())


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--source', type=Path, required=True)
    parser.add_argument('--reference-fixture', type=Path, required=True)
    parser.add_argument('--out', type=Path, required=True)
    args = parser.parse_args()
    root, out = args.source.resolve(), args.out.resolve()
    out.mkdir(parents=True)
    inherited = REPO/'scripts/check-ios26-dsi-wire-idle375.py'
    reference = args.reference_fixture.resolve()
    template = runpy.run_path(str(inherited))['FIXTURE']
    assert template.count('int main()') == 1
    (out/'wire-fixture.inc').write_text(template.replace('int main()', 'void retainedWireChecks()')
        .replace('"reference-probe.cpp"', json.dumps(str(reference))))
    owner = root/'ZornUiSceneService269.cpp'
    assert owner.read_text().count('liveMode, notice, noticeContext,\n                [](uint32_t us) { IODelay(us); });') == 1
    code = HERE/'check.cpp'
    binary = out/'check'
    command = ['xcrun', 'clang++', '-std=c++17', '-g', '-O1', '-Wno-return-type', '-fsanitize=address,undefined',
               '-fno-sanitize-recover=all', '-I', str(root), '-I', str(out), str(code), '-o', str(binary)]
    subprocess.run(command, check=True)
    run = subprocess.check_output([str(binary)], text=True).strip()
    result = dict(passed=True, command=command, result=run, checks=['1000 completion phase offsets',
        '2-TE uses legacy wait', 'no fast wait without latch and kickoff', 'dropped lease', 'late wake',
        '100 ms completion deadline', '200-sample cap on stalled clock', 'prior DSI busy refusal'],
        sources=[pin(p) for p in (code, owner, inherited, reference, root/'ZornDpuAutoRefreshTransfer340.h',
                                 root/'ZornScanoutLive348.h')], physical_screen_fps=None)
    (out/'result.json').write_text(json.dumps(result,indent=2,sort_keys=True)+'\n')
    print(run)


if __name__ == '__main__':
    main()
