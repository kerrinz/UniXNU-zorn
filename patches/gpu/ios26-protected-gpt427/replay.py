#!/usr/bin/env python3
"""Link and verify K80 v427 with window-based native log admission."""

import argparse
import difflib
import hashlib
import json
from pathlib import Path
import subprocess
import sys


HERE = Path(__file__).resolve().parent
REPO = HERE.parents[2]
BASE = REPO/'docs/evidence/k80-gpu-v426-record-gpt-offline-2026-11-20.json'
REPLAY_SHA = 'ebc017d2423b7f734cb16394f11fb4bdd27d3a1c685f81e8879ae9e660845258'
GPT = 'ZornPlatformGptPins26.h'


def write_once(path, data):
    if path.exists():
        if path.read_text() != data:
            raise ValueError(f'Archived v427 input differs: {path}')
    else:
        with path.open('x') as stream:
            stream.write(data)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('project',type=Path)
    args = parser.parse_args()
    baseline = json.loads(BASE.read_text())
    receipt = baseline['verify_result']
    receipt_file = Path(receipt['path'])
    assert hashlib.sha256(receipt_file.read_bytes()).hexdigest() == receipt['sha256']
    parent = receipt_file.parent
    recipe = parent/'replay.py'
    old = recipe.read_bytes()
    if hashlib.sha256(old).hexdigest() != REPLAY_SHA:
        raise ValueError('The retained v426 link recipe changed')
    compiled_header = parent/'source'/GPT
    before = compiled_header.read_text()
    assert hashlib.sha256(before.encode()).hexdigest() == '5a5d42739d666bbbdd5bcb6661e3b36a2f010416f5a7c7aae078609447328659'
    selected = REPO/'native/ufs-read/ZornPlatformLogGpt26.h'
    after = selected.read_text()
    # Preserve the versioned board helper selected by the actual UFS recipe.
    after = after.replace('#include "ZornUnixnu64.h"',
                          '#include "../../../board/zorn/platform-base/ufs-read/ZornUnixnu64.h"')
    staging = parent.parent/'v427-protected-gpt-inputs'
    staging.mkdir(exist_ok=True)
    patch = staging/'window-admission.patch'
    write_once(patch,''.join(difflib.unified_diff(before.splitlines(keepends=True),after.splitlines(keepends=True),
                                                fromfile='a/'+GPT,tofile='b/'+GPT)))
    script = old.decode()
    edits = {
        f'CHECK = Path({str(HERE.with_name("ios26-record-gpt426")/"check.py")!r})': f'CHECK = Path({str(HERE/"check.py")!r})',
        '    assert not (staged / GPT).exists()\n    shutil.copyfile(original_pins, staged / GPT)':
            '    exact(staged / GPT, sha(original_pins))',
        "    assert baseline['version'] == 424": "    assert baseline['version'] == 426",
        '''            assert actual_deps == expected_deps, (actual_deps - expected_deps, expected_deps - actual_deps)''':
            '''            added = actual_deps - expected_deps
            removed = expected_deps - actual_deps
            assert {p.name for p in removed} == {'ZornSha256.h'}, removed
            assert {p.name for p in added} <= {'crc.h', 'string.h'}, added
            write(home/'new-header-bindings.json', {'added':{str(p):sha(p) for p in sorted(added)},
                                                   'removed':{str(p):sha(p) for p in sorted(removed)}})''',
    }
    for original, replacement in edits.items():
        if script.count(original) != 1:
            raise ValueError(f'The retained recipe edit point differs: {original}')
        script = script.replace(original,replacement)
    generated = staging/f'run-native-replay-{hashlib.sha256(script.encode()).hexdigest()[:12]}.py'
    write_once(generated,script)
    subprocess.run([sys.executable,'-B',str(generated),str(args.project.resolve()),'--baseline',str(BASE),
                    '--patch',str(patch),'--label','v427-protected-gpt'],check=True)


if __name__ == '__main__':
    main()
