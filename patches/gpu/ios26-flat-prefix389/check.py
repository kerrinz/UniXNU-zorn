#!/usr/bin/env python3
"""Run the two exact scaler sources against the same host framebuffer images."""
import argparse
import hashlib
import json
from pathlib import Path
import runpy
import subprocess


HERE = Path(__file__).resolve().parent
SCENES = ('uniform', 'blocks', 'gradient', 'noise', 'right_edge_change', 'small_interior_change')
MOCK_FRAMEBUFFER = '''
struct RowJob;
struct IOMobileFramebuffer {
    uint32_t fPanelHeight = PanelHeight, fRowBytes = PanelWidth * 4;
    uint32_t fColumn[PanelWidth]{};
    uint16_t fColumnWeight[PanelWidth]{};
    bool fDiff = false;
    unsigned fDiffPixels = 0, fDiffLeft = ~0u, fDiffRight = 0, fDiffTop = ~0u, fDiffBottom = 0;
    __attribute__((noinline)) void drawRowsImpl(const RowJob *, int32_t, int32_t, uint32_t *);
};
'''


def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument('--previous', type=Path, required=True)
    ap.add_argument('--source', type=Path, required=True)
    ap.add_argument('--out', type=Path, required=True)
    args = ap.parse_args()
    output = args.out.resolve()
    output.mkdir()
    row_fixture = HERE.with_name('ios26-atomic-row-claims382') / 'check.py'
    extract = runpy.run_path(str(row_fixture))['extract']
    fixture = (HERE / 'check.cpp.in').read_text()
    pins = {}
    for role, source_dir in (('before', args.previous), ('after', args.source)):
        work = output / role
        work.mkdir()
        source = source_dir.resolve() / 'MiniIOMobileFramebuffer.cpp'
        extract(source, work)
        pins[role] = dict(path=str(source), sha256=digest(source))
        fixture = fixture.replace(f'@{role.upper()}_ROWS@', f'namespace {role} {{\n{MOCK_FRAMEBUFFER}'
                                  f'#include "{role}/rows.inc"\n}}')
    driver = output / 'compare.cpp'
    driver.write_text(fixture)
    results = {}
    for name, flags in (('benchmark', ()), ('sanitizers', ('-fsanitize=address,undefined', '-fno-sanitize-recover=all'))):
        binary = output / name
        command = ['xcrun', 'clang++', '-std=c++17', '-O2', '-fno-builtin', '-mno-implicit-float',
                   '-DZORN_IOS26=1', '-I'+str(args.source.resolve()), *flags, str(driver), '-o', str(binary)]
        subprocess.run(command, check=True)
        invocation = [str(binary)] + (['--check-only'] if flags else [])
        lines = subprocess.check_output(invocation, text=True, timeout=60).splitlines()
        values = {}
        for index, line in enumerate(lines):
            number, before, after = line.split()
            assert int(number) == index
            values[SCENES[index]] = dict(v388_ms=float(before), v389_ms=float(after))
        assert tuple(values) == SCENES
        results[name] = dict(command=command, invocation=invocation, matched_scenes=list(values))
        if not flags:
            results[name].update(alternating_pairs_per_scene=33, discarded_warmup_pairs=5, medians=values)
    (output / 'result.json').write_text(json.dumps(dict(passed=True, source_files=pins, **results,
        all_pixels_equal=True, flat_prefix_and_filter_boundary_checked=True, physical_screen_fps=None, phone_access=False),
        indent=2) + '\n')
    print(json.dumps(results['benchmark']['medians']))


if __name__ == '__main__':
    main()
