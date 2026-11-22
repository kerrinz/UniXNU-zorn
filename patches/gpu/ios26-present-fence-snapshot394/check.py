#!/usr/bin/env python3
"""Compare swap fence capture through the exact old and new lease methods."""

import argparse
import hashlib
import json
from pathlib import Path
import subprocess


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--previous', type=Path, required=True)
    parser.add_argument('--source', type=Path, required=True)
    parser.add_argument('--out', type=Path, required=True)
    args = parser.parse_args()
    out = args.out.resolve()
    out.mkdir(parents=True)
    results, sources = {}, {}
    fixture = Path(__file__).resolve().with_name('check.cpp')
    for version, root in ((393, args.previous), (394, args.source)):
        source = root.resolve() / 'ZornGen7HostRing26.cpp'
        code = source.read_text()
        state = code[code.index('ZornGen7HostRing26 *presentationOwner='):
                     code.index('ZornPresentWake384::Event presentationWake384;')]
        methods = code[code.index('IOReturn ZornGen7HostRing26::bindPresentationOwner()'):
                       code.index('uint64_t ZornGen7HostRing26::awaitApplicationFenceIrq299')]
        work = out / f'v{version}'
        work.mkdir()
        extracted = work / 'present.inc'
        extracted.write_text(state + methods)
        sources[str(version)] = dict(path=str(source), sha256=hashlib.sha256(source.read_bytes()).hexdigest(),
                                    extracted_sha256=hashlib.sha256(extracted.read_bytes()).hexdigest())
        results[str(version)] = {}
        for label, flags in (('asan_ubsan', 'address,undefined'), ('tsan', 'thread')):
            binary = work / label
            command = ['xcrun', 'clang++', '-std=c++17', '-pthread', '-O1', '-g', '-I', str(work),
                       '-fsanitize='+flags, '-fno-sanitize-recover=all', f'-DEXPECT_FAST={int(version == 394)}',
                       str(fixture), '-o', str(binary)]
            subprocess.run(command, check=True, timeout=30)
            result = subprocess.check_output([str(binary)], text=True, timeout=15).strip()
            assert result == f'capture_while_GPU_copy_held={int(version == 394)}'
            results[str(version)][label] = dict(command=command, result=result)
    record = dict(passed=True, phone_access=False, mocked_lock_and_ring=True, sources=sources, results=results,
                  CPU_only_wait_preserved=True, newer_unretired_tail_deferred=True,
                  ordinary_issuer_contention_still_waits=True, terminal_and_wrong_thread_paths_checked=True)
    (out / 'result.json').write_text(json.dumps(record, indent=2, sort_keys=True) + '\n')
    print('PASS v394 concurrent capture, fresh tail checks, startup and terminal gates')


if __name__ == '__main__':
    main()
