#!/usr/bin/env python3
"""Compare mapped-ring reads, command snapshots and board ordering against v401."""

import argparse
import json
from pathlib import Path
import subprocess


HERE = Path(__file__).resolve().parent


def run(*args):
    return subprocess.check_output(args, text=True).strip()


def extract_board(source, output):
    board = (source/'ZornGen7HostRing26.cpp').read_text()
    start = 'int ZornGen7HostRing26::nativeBarrier('
    end = 'int ZornGen7HostRing26::nativeAcquire('
    assert board.count(start) == board.count(end) == 1
    method = board[board.index(start):board.index(end)]
    barrier = '__asm__ volatile("dsb sy" ::: "memory")'
    assert method.count(barrier) == 2
    (output/'native-publish.inc').write_text(method.replace(
        barrier, '++static_cast<ZornGen7HostRing26 *>(p)->barriers'))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('project', type=Path)
    parser.add_argument('parent', type=Path)
    parser.add_argument('candidate', type=Path)
    parser.add_argument('output', type=Path)
    args = parser.parse_args()
    output = args.output.resolve()
    output.mkdir(parents=True, exist_ok=True)
    if args.parent.name != 'source' or not args.parent.resolve().is_relative_to(args.project.resolve()):
        raise ValueError('Expected the exact parent source archive')
    progress, = args.parent.parent.parent.glob('k80-gpu-v373-*/host-tests/fence-progress')
    paths = args.parent.parent / 'link.filelist'
    pm4, = [Path(line) for line in paths.read_text().splitlines() if line.endswith('/AdrenoPM4.o')]
    pm4_source, = [Path(word) for word in pm4.with_suffix('.d').read_text().split() if word.endswith('/AdrenoPM4.c')]
    pm4_object = output/'AdrenoPM4.o'
    run('xcrun', 'clang', '-O2', '-c', str(pm4_source), '-o', str(pm4_object))
    result = {}
    for label, source in [('parent', args.parent), ('candidate', args.candidate)]:
        run_dir = output / label
        run_dir.mkdir(exist_ok=True)
        ring = source/'direct-ring'
        code = (ring/'NativeAdrenoRing.cpp').read_text()
        read = 'ring_[(next_+i)&mask]'
        assert code.count(read) == 1
        unit = run_dir/'ring-with-read-counter.cpp'
        unit.write_text('extern unsigned int noteDiagnosticRead(unsigned int);\n' + code.replace(read, f'noteDiagnosticRead({read})'))
        flags = ('xcrun', 'clang++', '-std=c++17', '-O2', '-Wall', '-Wextra', '-Werror', '-fsanitize=undefined',
                 '-fno-sanitize-recover=all', f'-DBASELINE={int(label == "parent")}')
        target = run_dir/'ring'
        run(*flags, '-I', str(progress), '-I', str(ring), '-I', str(pm4_source.parent),
            str(HERE/'check.cpp'), str(unit), str(pm4_object), '-o', str(target))
        keys = ('packet_digest', 'diagnostic_ring_reads')
        result[label] = dict(zip(keys, map(int, run(str(target)).split()), strict=True))
        extract_board(source, run_dir)
        board = run_dir/'board'
        run(*flags, '-I', str(run_dir), str(HERE/'check-board.cpp'), '-o', str(board))
        run(str(board))
    assert result['parent']['packet_digest'] == result['candidate']['packet_digest']
    assert result['parent']['diagnostic_ring_reads'] == 8192 * (46 + 106 + 580)
    assert result['candidate']['diagnostic_ring_reads'] == 8192 * (42 + 42 + 68)
    result['parent']['success_board_barriers'] = 2
    result['candidate']['success_board_barriers'] = 1
    result.update(framed_cases=8192 * 3, raw_cases=2, overlapping_cases=2,
                  failed_publish_keeps_pointer=True, guard_refusal_drain=True, capacity_case=True,
                  packet_source=str(pm4_source), sanitizer='undefined-behavior')
    (output/'result.json').write_text(json.dumps(result, indent=2, sort_keys=True)+'\n')
    print(json.dumps(result))


if __name__ == '__main__':
    main()
