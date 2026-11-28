#!/usr/bin/env python3
"""Exercise the real baseline and patched XNU syscall bodies on the host."""
import argparse
import json
from pathlib import Path
import runpy
import shutil
import subprocess

HERE = Path(__file__).resolve().parent
REPO = HERE.parents[2]
RELEASE = runpy.run_path(str(REPO/'scripts/build-ios26-release.py'))


def body(path):
    text = path.read_text()
    start = 'int\ngetattrlistbulk(proc_t p,'
    end = '\nstatic int\nattrlist_unpack_fixed('
    if text.count(start) != 1 or text.count(end) != 1:
        raise ValueError('Unexpected syscall boundaries')
    return text[text.index(start):text.index(end)]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--source', type=Path, required=True)
    parser.add_argument('--out', type=Path, required=True)
    args = parser.parse_args()
    out = args.out.resolve()
    out.mkdir()
    plan = json.loads(RELEASE['PROFILE'].read_text())
    entry, = (item for item in plan['kernel_patches'] if item['source'] == 'bsd/vfs/vfs_attrlist.c')
    source = RELEASE['require_hash'](args.source/entry['source'], entry['source_sha256'])
    target = out/entry['source']
    target.parent.mkdir(parents=True, exist_ok=True)
    shutil.copyfile(source, target)
    old = body(target)
    RELEASE['apply_kernel_patches'](out, [entry])
    template = (HERE/'check-union-bulk.c.in').read_text()
    for name, source, expected in [('baseline', old, 0), ('patched', body(out/'bsd/vfs/vfs_attrlist.c'), 1)]:
        c = out/(name+'.c')
        c.write_text(template.replace('/* XNU_BODY */', source))
        command = ['xcrun','clang','-std=gnu17','-g','-O1','-fsanitize=address,undefined',
                   '-fno-omit-frame-pointer','-Wall','-Wextra','-Werror',
                   '-Wno-unused-parameter','-Wno-unused-function',f'-DEXPECT_UNION={expected}',
                   str(c),'-o',str(out/name)]
        subprocess.run(command, check=True)
        result = subprocess.check_output([out/name], text=True)
        print(result, end='')
        (out/(name+'.result.json')).write_text(json.dumps(dict(command=command,
            source_sha256=RELEASE['sha256'](c), result=result),indent=2)+'\n')


if __name__ == '__main__':
    main()
