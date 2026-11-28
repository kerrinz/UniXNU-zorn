#!/usr/bin/env python3
"""Reproduce false-success output and exercise the pinned native source patch."""
import argparse
import copy
import hashlib
import json
from pathlib import Path
import runpy
import subprocess

HERE = Path(__file__).resolve().parent
REPO = HERE.parents[2]


def pin(path):
    return dict(path=str(path), sha256=hashlib.sha256(path.read_bytes()).hexdigest())


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--source', type=Path, required=True)
    parser.add_argument('--out', type=Path, required=True)
    args = parser.parse_args()
    out = args.out.resolve()
    out.mkdir(parents=True, exist_ok=False)
    build = runpy.run_path(str(HERE.with_name('ios26-unixnu-ramblock')/'build-writable.py'))
    original = args.source.resolve(strict=True)
    fixed, record = build['prepare_keystore_output'](original, out/'source')
    template = (HERE/'check-output.cpp.in').read_text()
    results = {}
    for name, body in (('before', original.read_text()), ('after', fixed)):
        start = body.index('IOReturn\nAppleKeyStoreUserClient::answer(')
        end = body.index('\nIOReturn\nAppleKeyStoreUserClient::externalMethod', start)
        actual = body[start:end]
        src = out/(name+'.cpp')
        src.write_text(template.replace('/* ACTUAL_ANSWER */', actual))
        cmd = ['clang++', '-std=c++17', '-Wall', '-Wextra', '-Werror',
               '-fsanitize=address,undefined', '-fno-omit-frame-pointer', str(src), '-o', str(out/name)]
        subprocess.run(cmd, check=True)
        run = subprocess.run([str(out/name)], capture_output=True, text=True)
        (out/(name+'.log')).write_text(run.stdout+run.stderr)
        results[name] = dict(command=cmd, exit=run.returncode, output=run.stdout, source=pin(src))
    assert results['before']['exit']==1 and 'tests=11 failures=4' in results['before']['output']
    assert results['after']['exit']==0 and 'tests=11 failures=0' in results['after']['output']
    pack = runpy.run_path(str(HERE.with_name('ios26-unixnu-ramblock')/'pack-trial.py'))
    pack['verify_keystore_output'](record)
    for field in ('source', 'patch'):
        bad = copy.deepcopy(record)
        bad[field]['sha256' if field=='source' else 'result_sha256']='0'*64
        try:
            pack['verify_keystore_output'](bad)
        except ValueError:
            pass
        else:
            raise AssertionError('Mismatched output input accepted')
    bad_source=out/'altered.cpp'
    bad_source.write_text(original.read_text()+'\n')
    for source, label in ((bad_source,'changed'), (Path(record['source']['path']),'already-patched')):
        try:
            build['prepare_keystore_output'](source, out/label)
        except ValueError:
            pass
        else:
            raise AssertionError('Changed source accepted')
    receipt=dict(passed=True, inputs=[pin(original),pin(HERE/'output-completion.patch'),
                 pin(HERE/'check-output.cpp.in'),pin(Path(__file__).resolve())], patch=record,
                 results=results, source_and_pack_refusals=4, phone_access=False)
    (out/'result.json').write_text(json.dumps(receipt,indent=2)+'\n')
    print(json.dumps(dict(passed=True, original_failures=4, patched_failures=0, tests=11)))


if __name__=='__main__':
    main()
