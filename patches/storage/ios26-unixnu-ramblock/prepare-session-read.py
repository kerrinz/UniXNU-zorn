#!/usr/bin/env python3
"""Pin a retained SpringBoard preference for a K80 read-completion observation."""
import argparse
import hashlib
import json
from pathlib import Path
import re
import runpy
import tempfile

HERE = Path(__file__).resolve().parent
VERIFY = runpy.run_path(str(HERE / 'verify-data-snapshot.py'))
NAME = 'mobile/Library/Preferences/com.apple.springboard.plist'


def pin(path):
    return dict(path=str(path.resolve(strict=True)), sha256=VERIFY['digest'](path))


def header(record):
    witness = record['retained']
    digest = witness['sha256']
    if (witness['path'] != NAME or not witness['present'] or not 0 < witness['bytes'] <= 16384
            or not re.fullmatch('[0-9a-f]{64}', digest) or digest == record['initial']['sha256']):
        raise ValueError('Expected a bounded SpringBoard preference changed since installation')
    values = ', '.join('0x' + digest[i:i + 2] for i in range(0, len(digest), 2))
    return (f'#define ZORN_PREF_BYTES {witness["bytes"]}u\n'
            f'static const unsigned char zornPreferenceDigest[32] = {{ {values} }};\n')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ('snapshot', 'initial-seed-record', 'out'):
        parser.add_argument('--' + name, type=Path, required=True)
    args = parser.parse_args()
    snapshot = args.snapshot.resolve(strict=True)
    raw = json.loads(snapshot.read_text())
    binding = VERIFY['FORMAT']['apfs_identity'](raw.get('retained_apfs'))
    image = VERIFY['FORMAT']['checked_image'](snapshot, raw, 4 << 30)
    proof_path = snapshot.with_name('template-proof.json')
    proof = json.loads(proof_path.read_text())
    if (proof['run'] != raw['run'] or not proof['read_only_mount'] or proof['image_sha256'] != raw['image_sha256']
            or VERIFY['digest'](image) != raw['image_sha256']):
        raise ValueError('Snapshot differs from the recovered installation')
    if proof['journal_replay_on_local_clone']:
        image = snapshot.with_name('journal-replay.hfsx')
    if image.resolve() != image or image.stat().st_mode & 0o222 or VERIFY['digest'](image) != proof['inspected_image_sha256']:
        raise ValueError('Read-only inspection image differs from the recovered volume')
    seed = json.loads(args.initial_seed_record.read_text())
    template, = [entry['source'] for entry in seed['entries'] if entry['path'] == '/' + NAME]
    if (not seed['verified'] or not seed['skipsetup'] or pin(Path(template['path']))['sha256'] != template['sha256']
            or pin(Path(seed['seed']['path']))['sha256'] != seed['seed']['sha256']):
        raise ValueError('Initial installation template or its seed changed')
    with tempfile.TemporaryDirectory() as tmp:
        point = Path(tmp).resolve() / 'volume'
        if binding:
            mounted = VERIFY['apfs_image'](image, point, binding, owners=False)
        else:
            mounted = runpy.run_path(str(VERIFY['GPU'] / 'stage-root.py'))['donor_image'](image, point, owners=False)
        with mounted as volume:
            retained = VERIFY['file_witness'](volume, NAME)
    result = dict(run=raw['run'], snapshot=pin(snapshot), proof=pin(proof_path), baseline_image=pin(image),
                  initial_seed=seed['seed']['sha256'], initial=dict(bytes=template['bytes'], sha256=template['sha256']),
                  retained=retained)
    result['header_sha256'] = hashlib.sha256(header(result).encode()).hexdigest()
    with args.out.open('x') as output:
        json.dump(result, output, indent=2)
        output.write('\n')


if __name__ == '__main__':
    main()
