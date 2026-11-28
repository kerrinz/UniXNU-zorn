#!/usr/bin/env python3
"""Decode native lsd fcntl observations from a recovered one-shot K80 run."""

import argparse
import hashlib
import json
from pathlib import Path
import re

APPS = ('com.apple.calculator', 'com.apple.weather', 'com.apple.Preferences')
RESULTS = ('signature_available', 'blob_add_failed', 'signature_lookup_missing',
           'platform_query_yes', 'platform_query_no', 'signature_available_on_platform')


def decode(raw, tag):
    early = f'K80 GPU PROGRESS {tag} '.encode()
    progress = []
    cadence = None
    for line in raw.splitlines():
        if line.startswith(b'K80 GPU PROGRESS '):
            if not line.startswith(early):
                raise ValueError('Progress record belongs to another boot')
            cadence = None
            fields = re.findall(rb'(?:^|,)sasc=([^,]*)', line[len(early):])
            if fields:
                if len(fields) != 1 or not re.fullmatch(rb'[a-f0-9]{6}', fields[0]):
                    raise ValueError('Malformed progress signature record')
                progress.append(('progress', int(fields[0], 16)))
        elif match := re.fullmatch(rb'K80 CAD571 ([0-9]+) [0-9]+ [a-f0-9]{16}', line):
            cadence = match[1]
        elif line.startswith(b'K80 SASC '):
            match = re.fullmatch(rb'K80 SASC ([0-9]+) ([a-f0-9]{6})', line)
            if not match or match[1] != cadence:
                raise ValueError('Signature record does not match its cadence transfer')
            cadence = None
            progress.append(('cadence', int(match[2], 16)))

    seen = 0
    for _, mask in progress:
        if mask & 0xC0C0C0 or (seen & mask) != seen:
            raise ValueError('Invalid or non-cumulative signature mask')
        seen = mask
    return dict(progress_packets=sum(source == 'progress' for source, _ in progress),
                cadence_packets=sum(source == 'cadence' for source, _ in progress),
                last_mask=f'{seen:06x}' if progress else None,
                apps={app: [label for bit, label in enumerate(RESULTS) if seen & (1 << (8 * i + bit))]
                      for i, app in enumerate(APPS)})


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('scope', type=Path)
    parser.add_argument('output', type=Path)
    args = parser.parse_args()
    scope = args.scope.resolve(strict=True)
    run = json.loads((scope / 'trial/run.json').read_text())
    serial = json.loads((scope / 'trial/serial-receipt.json').read_text())
    identity = json.loads((scope / 'record-id.json').read_text())
    tag = identity['run_id']
    if (not re.fullmatch('[0-9a-f]{32}', tag) or tag[:12] not in run['scope']
            or serial['boot_tag'] != tag or serial['errors'] or not serial['ended']
            or run['boot_attempts'] != 1 or run.get('recovery_identity_after', {}).get('family') != 'TWRP'):
        raise ValueError('Expected the matching one-shot CDC archive and confirmed TWRP return')
    capture = scope / 'trial/cdc.raw'
    raw = capture.read_bytes()
    result = dict(scope=run['scope'], boot_tag=tag, cdc_sha256=hashlib.sha256(raw).hexdigest(),
                  **decode(raw, tag))
    with args.output.open('x') as stream:
        json.dump(result, stream, indent=2)
        stream.write('\n')
    print(json.dumps(result))


if __name__ == '__main__':
    main()
