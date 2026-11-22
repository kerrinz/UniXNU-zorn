#!/usr/bin/env python3
"""Rebuild the exact screen workload with a bounded end-of-window marker."""
import argparse
import hashlib
import json
from pathlib import Path
import shutil
import subprocess
import sys


HERE = Path(__file__).resolve().parent
REPO = HERE.parents[2]
STOCK = REPO / 'native/ios26/userland/screen-probe'
BASELINE = REPO / 'docs/evidence/k80-metal-screen-probe-offline-2026-11-20.json'
ROLES = {'K80_arm64e': 'arm64e', 'reference_arm64': 'arm64'}


def pin(path):
    path = path.resolve()
    with path.open('rb') as stream:
        return dict(path=str(path), bytes=path.stat().st_size,
                    sha256=hashlib.file_digest(stream, 'sha256').hexdigest())


def verify(path, ref):
    actual = pin(path)
    if any(actual[field] != ref[field] for field in ('bytes', 'sha256')):
        raise ValueError(f'Historical input changed: {path}')
    return path


def load(path):
    return json.loads(path.read_bytes())


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--out', required=True, type=Path)
    parser.add_argument('--metallib', required=True, type=Path)
    args = parser.parse_args()
    baseline = load(BASELINE)
    retained = {role: load(verify(Path(baseline['application_builds'][role]['path']),
                                  baseline['application_builds'][role])) for role in ROLES}
    control, reference = (retained[role] for role in ROLES)
    assert control['sources'] == reference['sources']
    shader = verify(args.metallib.resolve(), control['retained_metallib'])
    staged = args.out.resolve() / 'source'
    verified = [verify(STOCK / Path(row['path']).name, row) for row in control['sources']]
    assert len(verified) == 4
    staged.parent.mkdir()
    staged.mkdir()
    for path in verified:
        shutil.copyfile(path, staged / path.name)
    patch = HERE / 'candidate.patch'
    subprocess.run(['git', 'apply', '--whitespace=error', patch], cwd=staged, check=True)
    subprocess.run(['git', 'apply', '--reverse', '--check', patch], cwd=staged, check=True)

    targets = {}
    for role, architecture in ROLES.items():
        output = staged.parent / role
        subprocess.run([sys.executable, '-B', str(staged / 'build.py'), '--metallib', str(shader),
                        '--arch', architecture, '--out', str(output)], check=True)
        targets[role] = pin(output / 'build.json')
    k80, sheng = (load(Path(targets[role]['path'])) for role in ROLES)
    assert k80['build_id'] == sheng['build_id'] and k80['sources'] == sheng['sources']
    assert k80['metallib']['sha256'] == sheng['metallib']['sha256'] == control['retained_metallib']['sha256']

    fixture = HERE / 'check-window.cpp'
    test = staged.parent / 'check-window'
    command = ['xcrun', 'clang++', '-std=c++17', '-O2', '-Wall', '-Wextra', '-Werror',
               '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
               '-I', str(staged), str(fixture), '-o', str(test)]
    subprocess.run(command, check=True)
    result = subprocess.check_output([test], timeout=15, text=True).strip()
    receipt = dict(status='paired-applications-linked-window-test-passed', build_id=k80['build_id'],
                   builds=targets, baseline=pin(BASELINE), patch=pin(patch), recipe=pin(Path(__file__)),
                   test=dict(fixture=pin(fixture), command=command, output=result),
                   installed=False, allow_boot=False, phone_access=False)
    (staged.parent / 'pair.json').write_text(json.dumps(receipt, indent=2) + '\n')
    print(result)


if __name__ == '__main__':
    main()
