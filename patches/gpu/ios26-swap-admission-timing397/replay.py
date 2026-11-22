#!/usr/bin/env python3
"""Build the checked v397 framebuffer and CDC queue timing source."""

import argparse
import hashlib
from pathlib import Path
import subprocess
import sys
from tempfile import TemporaryDirectory


HERE = Path(__file__).resolve().parent
REPO = HERE.parents[2]
ORIGINAL_SHA256 = '248bf4d653d57c9b98bf78336b853a0421bb4eaf6eea697127784058afc76634'


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('project', type=Path)
    args = parser.parse_args()
    original = HERE.with_name('ios26-flat-prefix389') / 'replay.py'
    template = original.read_bytes()
    if hashlib.sha256(template).hexdigest() != ORIGINAL_SHA256:
        raise ValueError('The retained display replay differs from the reviewed input')
    edits = {
        'HERE = Path(__file__).resolve().parent': f'HERE = Path({str(original.parent)!r})',
        r"""    if len(patch_stats) != 1 or patch_stats[0].split('\t')[-1] != f'{DISPLAY}.cpp':
        raise ValueError('Expected a patch limited to MiniIOMobileFramebuffer.cpp')""":
            r"""    header = 'ZornQueueAdmission397.h'
    targets = {f'{DISPLAY}.cpp', 'ZornUfsOwner26.cpp', header}
    if len(patch_stats) != len(targets) or {item.split('\t')[-1] for item in patch_stats} != targets:
        raise ValueError('The queue timing patch file set differs')""",
        '    for name in sorted(changed):\n        exact(source / name, before[\'changed_sources\'][name][\'after\'])':
            """    assert baseline['version'] == 396 and not (source / header).exists()
    for name in sorted(changed):
        exact(source / name, before['changed_sources'][name]['after'])""",
        """    display, = [p for p in objects_by_input.values() if p.stem.endswith('-' + DISPLAY)]""":
            """    display, = [p for p in objects_by_input.values() if p.stem.endswith('-' + DISPLAY)]
    ufs, = [p for p in objects_by_input.values() if p.stem.endswith('-ZornUfsOwner26')]
    for user in (display, ufs):
        assert str(staged / header) in user.with_suffix('.d').read_text().split()""",
        """changed_sources={name: dict(before=sha(source / name), after=sha(staged / name))
                                          for name in sorted(changed)}""":
            """changed_sources={name: dict(before=None if name == header else sha(source / name),
                                                     after=sha(staged / name))
                                          for name in sorted(changed | {header})}""",
    }
    command = template.decode()
    for old, new in edits.items():
        if command.count(old) != 1:
            raise ValueError('An expected edit point in the display replay differs')
        command = command.replace(old, new)
    with TemporaryDirectory(prefix='zorn-swap-admission-') as scratch:
        replay = Path(scratch) / 'replay.py'
        replay.write_text(command)
        subprocess.run([sys.executable, '-B', str(replay), str(args.project.resolve()),
                        '--label', 'v397-swap-admission-timing', '--baseline',
                        str(REPO / 'docs/evidence/k80-gpu-v396-dsi-queued-successor-offline-2026-11-20.json'),
                        '--patch', str(HERE / 'candidate.patch')], check=True)


if __name__ == '__main__':
    main()
