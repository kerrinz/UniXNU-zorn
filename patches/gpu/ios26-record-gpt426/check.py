#!/usr/bin/env python3
"""Replay the archived GPT pair through the exact linked v424 and v426 log writers."""

import argparse
import hashlib
import json
from pathlib import Path
import subprocess
import sys

HERE = Path(__file__).resolve().parent
REPO = HERE.parents[2]
GPT_HEADER = 'ZornPlatformGptPins26.h'
OLD_SHA = '805ce4c56845eab353f29c3284bd3b12a505a130d0d017819ce05a4ff02353f8'
NEW_SHA = '5a5d42739d666bbbdd5bcb6661e3b36a2f010416f5a7c7aae078609447328659'


def pin(path, expected=None):
    path = Path(path).resolve()
    with path.open('rb') as stream:
        digest = hashlib.file_digest(stream, 'sha256').hexdigest()
    if expected is not None and digest != expected:
        raise ValueError(f'Exact input differs: {path}')
    return dict(path=str(path), sha256=digest, bytes=path.stat().st_size)


def source_inputs(dependencies):
    words = dependencies.read_text().split()
    paths = {}
    for name in (GPT_HEADER, 'ZornPlatformRecordIo26.inc', 'ZornSha256.h', 'ZornUnixnu64.h'):
        path, = {Path(word).resolve() for word in words if word.endswith('/' + name)}
        paths[name] = path
    return paths


def overlay(path, origin, selected):
    path.write_text(json.dumps({'version': 0, 'use-external-names': False,
        'roots': [{'type': 'file', 'name': str(origin), 'external-contents': str(selected)}]})+'\n')


def review_gpt():
    evidence_path = REPO/'docs/evidence/k80-gpt-recovery-readback-2026-11-20.json'
    evidence = json.loads(evidence_path.read_text())
    roles = ['reference_primary', 'reference_backup', 'observed_primary', 'observed_backup']
    windows = {role: pin(evidence['inputs'][role]['path'], evidence['inputs'][role]['sha256']) for role in roles}
    comparison = subprocess.check_output([sys.executable, '-B', str(REPO/'scripts/inspect-zorn-gpt-archive.py'),
        *(part for role in roles for part in ('--'+role.replace('_','-'), windows[role]['path']))], timeout=10)
    result = json.loads(comparison)
    assert evidence['serial'] == '92988a43' and evidence['slot'] == 'a'
    assert result['observed_pair_agrees'] and result['retained_pair_agrees']
    for side in ('primary','backup'):
        assert result[side] == evidence[side] and result[side]['attributes_only_delta']
        change, = result[side]['entry_changes']
        assert change['before']['name'] == 'vm-bootsys_b' and change['changed_attribute_bits'] == [55]
    assert result['protected_partitions'] == evidence['protected_partitions']
    return windows


def verify(dependencies, selected, output):
    output.mkdir(parents=True)
    paths = source_inputs(dependencies)
    origin = paths[GPT_HEADER]
    quoted_include = '../../../board/zorn/platform-base/ufs-read/ZornUnixnu64.h'
    resolved_include, = {word for word in dependencies.read_text().split() if word.endswith('/'+quoted_include)}
    assert Path(resolved_include).resolve() == paths['ZornUnixnu64.h']
    linked_include_root = resolved_include.removesuffix('/'+quoted_include)
    old, new = pin(origin, OLD_SHA), pin(selected, NEW_SHA)
    reports = {}
    windows = review_gpt()
    for profile, enable in [('v424', 0), ('v426', 1)]:
        target = output/profile
        compiler = ['xcrun','clang++','-std=c++17','-O1','-g','-Wall','-Wextra','-Werror',
                    '-fsanitize=address,undefined','-fno-sanitize-recover=all',
                    '-I'+str(paths['ZornSha256.h'].parent),
                    '-I'+linked_include_root,
                    '-DLINKED_GPT_HEADER="'+str(origin)+'"',
                    '-DLINKED_RECORD_IMPL="'+str(paths['ZornPlatformRecordIo26.inc'])+'"',
                    f'-DPOST_FLASH={enable}']
        if enable:
            mapping = output/'post-flash-verified.vfs.json'
            overlay(mapping, origin, selected)
            compiler.extend(['-ivfsoverlay',str(mapping)])
        compiler += [str(HERE/'check.cpp'),'-o',str(target)]
        subprocess.run(compiler,check=True,timeout=30)
        run = [str(target),*(pin['path'] for pin in windows.values())]
        message = subprocess.check_output(run,text=True,timeout=15).strip()
        reports[profile] = dict(compiler=compiler, command=run, passed=True, result=message)
        print(message)
    result = dict(passed=True, old_header=old, candidate_header=new,
                  linked_log_writer=pin(paths['ZornPlatformRecordIo26.inc']),
                  firmware_gate_source=pin(REPO/'patches/gpu/ios26-cdc-first332/candidate.patch'),
                  fixtures=reports, windows=windows, native_write_fixture_only=True,
                  sole_write_lba=49563392, device_access=False)
    (output/'result.json').write_text(json.dumps(result,indent=2)+'\n')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    for positional in ('dependencies','selected','output'):
        parser.add_argument(positional,type=Path)
    args = parser.parse_args()
    verify(args.dependencies.resolve(),args.selected.resolve(),args.output.resolve())
