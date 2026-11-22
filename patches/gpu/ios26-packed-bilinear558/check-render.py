"""Compare v555 and v558 native drawRows on host framebuffers, in both link orders."""
import argparse
import hashlib
import json
from pathlib import Path
import runpy
import subprocess

GPU = Path(__file__).resolve().parents[1]
BASE = GPU / 'ios26-flat-prefix389'
HEADERS = ('ZornLogicalScanout480.h', 'ZornGopLiveSession348.h', 'ZornPanelSampling383.h')


def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def render_fixture():
    fixture = (BASE / 'check.cpp.in').read_text()
    checks = (GPU / 'ios26-filtered-row-reuse405/repeated-rows.inc').read_text()
    checks += (GPU / 'ios26-vertical-pixel-pairs416/pair-check.inc').read_text()
    edits = {
        '#include <random>': '#include <random>\n#include <thread>',
        'namespace {': '#include "ZornLogicalScanout480.h"\n#include "ZornGopLiveSession348.h"\n'
                       'namespace Live348 = ZornGopLiveSession348;\nnamespace {',
        'double median(': checks + '\ndouble median(',
        'before_scratch(SourceWidth), after_scratch(SourceWidth)':
            'before_scratch(SourceWidth + PanelWidth), after_scratch(SourceWidth + PanelWidth)',
        'const auto original_job': 'auto original_job',
        'const auto candidate_job': 'auto candidate_job',
        '    checkPrefixBoundary();': '    original_job.repeatRowOffset = candidate_job.repeatRowOffset = SourceWidth;\n'
                                      '    checkPrefixBoundary();\n    checkRepeatedRows();\n    checkPixelPairs();',
    }
    for original, replacement in edits.items():
        if fixture.count(original) != 1:
            raise ValueError(f'Unexpected fixture at {original!r}')
        fixture = fixture.replace(original, replacement)
    return fixture


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for key in ('previous', 'source', 'out'):
        parser.add_argument('--' + key, type=Path, required=True)
    args = parser.parse_args()
    previous, source = args.previous.resolve(), args.source.resolve()
    for name in HEADERS:
        if digest(previous / name) != digest(source / name):
            raise ValueError(f'Host fixture needs separate compilation for differing {name}')
    args.out.mkdir(parents=True)
    legacy = runpy.run_path(str(BASE / 'check.py'))
    extract = runpy.run_path(str(GPU / 'ios26-atomic-row-claims382/check.py'))['extract']
    results = {}
    for order, trees in [('forward', (previous, source)), ('reverse', (source, previous))]:
        work = args.out.resolve() / order
        work.mkdir()
        fixture = render_fixture()
        for role, tree in zip(('before', 'after'), trees):
            directory = work / role
            directory.mkdir()
            extract(tree / 'MiniIOMobileFramebuffer.cpp', directory)
            fixture = fixture.replace(f'@{role.upper()}_ROWS@', f'namespace {role} {{\n'
                                      + legacy['MOCK_FRAMEBUFFER'] + f'#include "{role}/rows.inc"\n}}')
        driver = work / 'compare.cpp'
        driver.write_text(fixture)
        for mode, flags in [('sanitizers', ['-fsanitize=address,undefined', '-fno-sanitize-recover=all']),
                            ('benchmark', [])]:
            binary = work / mode
            subprocess.run(['xcrun', 'clang++', '-std=c++17', '-O2', '-fno-builtin', '-mno-implicit-float',
                            '-fno-strict-aliasing', '-DZORN_IOS26=1', '-I' + str(source), *flags,
                            driver, '-o', binary], check=True)
            output = subprocess.check_output([binary] + (['--check-only'] if flags else []), text=True, timeout=90)
            scenes = legacy['SCENES']
            lines = output.splitlines()
            assert len(lines) == len(scenes)
            for index, line in enumerate(lines):
                number, first, second = line.split()
                assert int(number) == index
                if not flags:
                    times = (first, second) if order == 'forward' else (second, first)
                    results.setdefault(order, {})[scenes[index]] = dict(zip(('baseline_ms', 'candidate_ms'), map(float, times)))
    report = dict(host_medians=results, all_pixels_equal=True, sanitizers_passed=True,
                  source_sha256=[digest(tree / 'MiniIOMobileFramebuffer.cpp') for tree in (previous, source)])
    (args.out / 'result.json').write_text(json.dumps(report, indent=2) + '\n')


if __name__ == '__main__':
    main()
