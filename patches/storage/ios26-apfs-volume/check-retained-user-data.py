#!/usr/bin/env python3
"""Compare logical mobile and keybag contents on a recovered HFSX and its exported APFS."""
import argparse
from collections import Counter
import hashlib
import json
import os
from pathlib import Path
import runpy
import stat
import tempfile
import unicodedata

HERE = Path(__file__).resolve().parent
VERIFY = runpy.run_path(str(HERE.parent / 'ios26-unixnu-ramblock/verify-data-snapshot.py'))
HFS = runpy.run_path(str(VERIFY['GPU'] / 'stage-root.py'))['donor_image']


def inventory(volume, domain):
    root = volume / domain
    if root.resolve(strict=True) != root or not root.is_dir():
        raise ValueError('Missing or linked user data directory')
    entries = {}
    pending = [root]
    while pending:
        for path in pending.pop().iterdir():
            name = unicodedata.normalize('NFD', path.relative_to(root).as_posix())
            if name in entries:
                raise ValueError('Ambiguous normalized path in user data')
            info = path.lstat()
            if stat.S_ISREG(info.st_mode):
                value = ('file', info.st_size, VERIFY['digest'](path))
            elif stat.S_ISLNK(info.st_mode):
                value = ('link', os.readlink(path))
            elif stat.S_ISDIR(info.st_mode):
                value = ('directory',)
                pending.append(path)
            else:
                value = ('special', stat.S_IFMT(info.st_mode), info.st_rdev)
            entries[name] = value
    return entries


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--export', required=True, type=Path)
    parser.add_argument('--out', required=True, type=Path)
    args = parser.parse_args()
    export_path = args.export.resolve(strict=True)
    metadata = json.loads(export_path.read_text())
    snapshot = Path(metadata['snapshot']['path'])
    if VERIFY['digest'](snapshot) != metadata['snapshot']['sha256']:
        raise ValueError('Export refers to a different recovery proof')
    proof = json.loads(snapshot.read_text())
    hfs = snapshot.with_name('journal-replay.hfsx')
    apfs = Path(metadata['candidate']['path'])
    for image, expected in ((hfs, metadata['previous_hfsx_sha256']), (apfs, metadata['candidate']['sha256'])):
        if image.resolve(strict=True) != image or image.stat().st_mode & 0o222 or VERIFY['digest'](image) != expected:
            raise ValueError('Expected the exact read-only input image')
    if (not proof['read_only_mount'] or not proof['journal_replay_on_local_clone']
            or proof['inspected_image_sha256'] != metadata['previous_hfsx_sha256']
            or proof['image_sha256'] != metadata['source_physical_sha256']):
        raise ValueError('Recovery and export image lineage differ')

    domains = ('mobile', 'keybags')
    with tempfile.TemporaryDirectory(dir=args.out.resolve().parent) as scratch:
        work = Path(scratch)
        with HFS(hfs, work / 'source', owners=False) as source:
            before = {domain: inventory(source, domain) for domain in domains}
        with VERIFY['apfs_image'](apfs, work / 'target', metadata, owners=False) as target:
            after = {domain: inventory(target, domain) for domain in domains}
    summary = {}
    for domain in domains:
        a, b = before[domain], after[domain]
        missing = len(a.keys() - b.keys())
        extra = len(b.keys() - a.keys())
        changed = sum(a[n] != b[n] for n in a.keys() & b.keys())
        summary[domain] = dict(kinds=dict(Counter(v[0] for v in a.values())), missing=missing,
                               extra=extra, changed=changed)
    equal = all(before[d] == after[d] for d in domains)
    result = dict(run=proof['run'], source_sha256=metadata['previous_hfsx_sha256'],
                  target_sha256=metadata['candidate']['sha256'], volume_uuid=metadata['volume_uuid'],
                  logical_contents_match=equal, domains=summary)
    with args.out.open('x') as stream:
        json.dump(result, stream, indent=2)
        stream.write('\n')
    if not equal:
        raise SystemExit('Retained user data differs; see per-domain counts')


if __name__ == '__main__':
    main()
