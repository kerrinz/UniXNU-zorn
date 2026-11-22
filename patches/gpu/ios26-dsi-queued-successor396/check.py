#!/usr/bin/env python3
"""Exercise the native DSI flush notification and the exact framebuffer queue boundaries."""

import argparse
import hashlib
import json
from pathlib import Path
import runpy
import subprocess


HERE = Path(__file__).resolve().parent
REPO = HERE.parents[2]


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
    adapted = template.replace('int main()', 'void retainedWireChecks()')
    (out/'wire-fixture.inc').write_text(adapted.replace('"reference-probe.cpp"', json.dumps(str(reference))))

    framebuffer = root/'MiniIOMobileFramebuffer.cpp'
    text = framebuffer.read_text()
    def extract(name, begin, end, after=0):
        start = text.index(begin, after)
        (out/(name+'.inc')).write_text(text[start:text.index(end, start)] + '\n')
    extract('admit', 'void IOMobileFramebuffer::admitDsiSuccessor396()', '\n#endif')
    extract('queue-limit', '    const auto queueLimit = [&] {', '\n\tfStatHeld')
    extract('queue-slot', '\tunsigned slot = (fSwapFirst + fSwapsWaiting)', '\n')
    extract('retire', '    const auto retireQueueHead =', '\n#if defined(ZORN_IOS26)\n    // GPU source')
    failure = text.index('        if (live->buffers.uncertain()) {', text.index('wrotePixels = live->transfer'))
    extract('terminal-close', '            IOLockLock(fSwapLock);',
            '            __atomic_store_n(&zornGopTransferUncertain339', failure)
    scene = root/'ZornUiSceneService269.cpp'
    assert 'liveMode, notice, noticeContext);' in scene.read_text()
    source = HERE/'check.cpp'
    binary = out/'check'
    command = ['xcrun','clang++','-std=c++17','-g','-O1','-DZORN_IOS26=1','-DZORN_TEST_ONE_TE=1',
               '-fsanitize=address,undefined','-fno-sanitize-recover=all','-I',str(root),'-I',str(out),
               str(source),'-o',str(binary)]
    subprocess.run(command, check=True, timeout=30)
    subprocess.run([binary], check=True, timeout=15)
    inputs = [framebuffer, scene, source, inherited, reference, *sorted(out.glob('*.inc'))]
    inputs.extend(root/name for name in ('ZornDpuAutoRefreshTransfer340.h','ZornScanoutLive348.h',
                                        'ZornScanoutFlipOwnership348.h','ZornGopLiveSession348.h'))
    (out/'result.json').write_text(json.dumps(dict(passed=True, phone_access=False, command=command,
        mocked_DSI=True, callback_before_completion=True, no_successor_before_confirmed_pending_flush=True,
        one_successor_and_queue_head_retained=True, uncertain_timeout_retains_buffer_and_queue=True,
        explicit_two_slot_mode_preserved=True,
        sha256={str(p):hashlib.sha256(p.read_bytes()).hexdigest() for p in inputs}),indent=2)+'\n')
    print('PASS real DSI guard, queue successor, completion and uncertain timeout')


if __name__ == '__main__':
    main()
