#!/usr/bin/env python3
"""Test the baseline and fixed K80 APFS getters against macOS volume and container UUIDs."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess

HERE = Path(__file__).resolve().parent
PROFILE = HERE.parents[2] / 'profiles/os/ios-26.6.2-23G90/native-release.json'


def build(source, reader, out, hash_field, openssl):
    apfs = source / 'bsd/miscfs/apfs'
    entries = [entry for entry in json.loads(PROFILE.read_text())['kernel_patches']
               if Path(entry['patch']).parent.name == HERE.name]
    expected = {'bsd/miscfs/apfs/' + name for name in ('apfs_lib.h', 'apfs_lib.c', 'apfs_vfsops.c')}
    if len(entries) != len(expected) or {entry['source'] for entry in entries} != expected:
        raise ValueError('The release must pin all three APFS sources used by the regression')
    for entry in entries:
        path = source / entry['source']
        if hashlib.sha256(path.read_bytes()).hexdigest() != entry[hash_field]:
            raise ValueError(f'Unexpected input for {hash_field}: {path}')
    body = (apfs / 'apfs_vfsops.c').read_text()
    begin = body.index('static int\napfs_vfs_getattr(')
    end = body.index('\n/* Nothing is ever dirty.', begin)
    host = out / 'tools/apfs'
    host.mkdir(parents=True)
    bsd = out / 'xnu/files/bsd'
    bsd.parent.mkdir(parents=True)
    bsd.symlink_to(source / 'bsd', target_is_directory=True)
    shutil.copyfile(reader / 'build-tool.sh', host / 'build-tool.sh')
    (host / 'host-shim').symlink_to(reader / 'host-shim', target_is_directory=True)
    (host / 'upstream-reader.c').symlink_to(reader / 'apfs-tool.c')
    harness = (HERE / 'check-volume-uuid.c.in').read_text().replace('/* XNU_GETTER */', body[begin:end])
    (host / 'apfs-tool.c').write_text(harness)
    env = dict(os.environ, LIBRARY_PATH=str(openssl / 'lib'),
               TOOL_CFLAGS=f'-I{openssl / "include"} -Wno-deprecated-declarations')
    exe = out / 'check-volume-uuid'
    subprocess.run(['/bin/bash', host / 'build-tool.sh', exe], env=env, check=True)
    return exe


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ('before', 'after', 'reader', 'cases', 'out', 'openssl'):
        parser.add_argument('--' + name, required=True, type=Path)
    args = parser.parse_args()
    cases = json.loads(args.cases.read_text())
    if not any(len(case['volumes']) > 1 for case in cases):
        parser.error('Include two sibling volumes whose UUIDs were read independently on macOS')
    out = args.out.resolve()
    out.mkdir()
    results = {}
    for name, source, field in [('baseline', args.before, 'source_sha256'), ('fixed', args.after, 'result_sha256')]:
        tool = build(source.resolve(strict=True), args.reader.resolve(strict=True), out / name, field, args.openssl)
        results[name] = []
        for case in cases:
            container, volumes = case['container_uuid'], case['volumes']
            if len({container, *volumes.values()}) != len(volumes) + 1:
                raise ValueError('Container and volume reference UUIDs must be distinct')
            output = subprocess.check_output([tool, case['image']], text=True)
            rows = [row.split('\t') for row in output.splitlines()]
            wanted = sorted((vol, container, uuid if name == 'fixed' else container) for vol, uuid in volumes.items())
            if sorted(tuple(row) for row in rows) != wanted:
                raise ValueError(f'{name} getter returned {rows} for {case["image"]}')
            results[name].append(dict(image=case['image'], returned=rows))
    (out / 'result.json').write_text(json.dumps(results, indent=2) + '\n')
    print('Reproduced the container UUID on the baseline and verified each mounted volume UUID after the fix.')


if __name__ == '__main__':
    main()
