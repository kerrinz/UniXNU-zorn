#!/usr/bin/env python3
"""Identify reads of previously recovered preference bytes from one completed K80 trial."""
import argparse
import hashlib
import json
from pathlib import Path
import re


def load(path):
    return json.loads(path.read_text())


def samples(data, tag):
    progress = re.findall(rb'^K80 GPU PROGRESS ([0-9a-f]{32}) (.*)$', data, re.M)
    if not progress or {t for t, _ in progress} != {tag.encode()}:
        raise ValueError('Expected one boot identity in the CDC stream')
    early = []
    for _, row in progress:
        match = re.search(rb',pref26=([0-9a-f]{4})(?=[,\s]|$)', row)
        if match:
            early.append(int(match[1], 16))
    packets = re.findall(rb'^K80 CAD571 (\d+) (\d+) [0-9a-f]+\r?\n'
                         rb'K80 SAOPEN \1 [0-9a-f]+\r?\nK80 PREF26 \1 ([0-9a-f]{4})\r?$', data, re.M)
    late = [(int(n), int(t), int(mask, 16)) for n, t, mask in packets]
    if not early and not late:
        raise ValueError('No complete session-read fields in this boot')
    for masks in (early, [m for _, _, m in late]):
        prev = 0
        for mask in masks:
            if mask > 0x7fff or mask & prev != prev:
                raise ValueError('Invalid or regressing preference mask')
            for shift in (0, 5, 10):
                group = (mask >> shift) & 31
                if group & 8 and group & 6 != 6:
                    raise ValueError('Matching digest without a complete read')
            prev = mask
    mask = (early[-1] if early else 0) | (late[-1][2] if late else 0)
    events = {}
    # XNU readv_internal places the open file's fg_cred in the VFS context.
    # This UID is not an independent observation of the process effective UID.
    for i, actor in enumerate(('cfprefsd_vfs_uid501', 'SpringBoard_vfs_uid501', 'cfprefsd_vfs_uid0')):
        group = mask >> (5 * i)
        events[actor] = {label:bool(group & (1 << bit)) for bit, label in enumerate(
            ('opened', 'read_bytes', 'full_length', 'retained_digest_matched', 'observer_copy_failed'))}
    return dict(early_masks=early, cadence_samples=late, actor_events=events)


def inspect(scope):
    trial = scope / 'trial'
    ident, bundle, ready = (load(scope / name) for name in ('record-id.json', 'bundle.json', 'ready.json'))
    claim, run, serial = (load(trial / name) for name in ('one-shot.claim.json', 'run.json', 'serial-receipt.json'))
    pins = bundle['pins']
    def archived(role):
        pin = pins[role]
        path = scope / 'archive' / role
        data = path.read_bytes()
        if Path(pin['archive']) != path or hashlib.sha256(data).hexdigest() != pin['sha256']:
            raise ValueError('Archived input changed: ' + role)
        return json.loads(data)
    witness = archived('session_read_witness')
    snapshot = archived('continuity_snapshot')
    live = load(scope / 'data-continuity.json')
    if (run['scope'] != bundle['scope'] or ready['scope'] != run['scope'] or claim['scope'] != run['scope']
            or claim['boot_sha256'] != ident['boot_sha256'] or ready['boot_sha256'] != ident['boot_sha256']
            or pins['kernel']['sha256'] != ident['kernel_sha256'] or pins['boot']['sha256'] != ident['boot_sha256']
            or not run['status'].startswith('recovered-') or run['boot_attempts'] != 1
            or not run['fastboot_returned_success'] or run['recovery_observed_seconds'] > bundle['timeout_seconds']
            or not run['BCB']['tail_preserved'] or not run['BCB']['full_page_readback']
            or not serial['ended'] or serial['errors'] or serial['boot_tag'] != ident['run_id']
            or witness['run'] != snapshot['run'] or witness['snapshot']['sha256'] != pins['continuity_snapshot']['sha256']
            or witness['proof']['sha256'] != pins['first_data_snapshot']['sha256']
            or set(live) != {'page_count', 'bitmap_sha256', 'captured_extents_sha256'}
            or any(v != snapshot[k] for k, v in live.items())
            or any((trial / name).exists() for name in ('data-header.claim.json','data-reset.claim.json'))):
        raise ValueError('Boot, continuity, witness or Recovery receipts differ')
    raw = (trial / 'cdc.raw').read_bytes()
    result = samples(raw, ident['run_id'])
    return dict(**ident, **result, retained=witness['retained'], initial=witness['initial'], prior_run=witness['run'],
                preboot_pages=live['page_count'], recovery=run['recovery_identity_after']['family'],
                recovery_seconds=run['recovery_observed_seconds'], cdc_sha256=hashlib.sha256(raw).hexdigest())


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('scope', type=Path)
    print(json.dumps(inspect(parser.parse_args().scope.resolve(strict=True)), indent=2))
