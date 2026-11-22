#!/usr/bin/env python3
"""Verify the wider calibrated K80 TE phase with the native re-arm fixture."""

import argparse
import json
from pathlib import Path
import shutil
import subprocess


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('source', type=Path)
    parser.add_argument('retained_fixture', type=Path)
    parser.add_argument('output', type=Path)
    args = parser.parse_args()
    args.output.mkdir(parents=True, exist_ok=False)
    for name in ('wire-fixture.inc', 'retained.cpp', 'guard.cpp', 'test.cpp'):
        shutil.copyfile(args.retained_fixture/name, args.output/name)
    source = args.retained_fixture/'window.cpp'
    text = source.read_text()
    for old, new in [('safe.safeLines == 1400','safe.safeLines == 1866'),
                     ('sample(2, 4599)','sample(2, 5065)'), ('sample(2, 4600)','sample(2, 5066)'),
                     ('early ? 4200 : 5700','early ? 4900 : 5700')]:
        assert text.count(old) == 1
        text = text.replace(old, new)
    (args.output/'window.cpp').write_text(text)
    binary = args.output/'test'
    command = ['xcrun','clang++','-std=c++17','-O1','-g','-Wno-return-type','-fsanitize=address,undefined',
               '-fno-sanitize-recover=all','-I',str(args.source),str(args.output/'test.cpp'),'-o',str(binary)]
    subprocess.run(command, check=True)
    result = subprocess.check_output([binary.resolve()], text=True)
    (args.output/'result.json').write_text(json.dumps(dict(passed=True, command=command, output=result,
        previous_cutoff_line=4600, verified_additional_write_line=4900, widened_cutoff_line=5066,
        any_device_access=False, actual_screen_fps_proven=False), indent=2)+'\n')
    print(result, end='')


if __name__ == '__main__':
    main()
