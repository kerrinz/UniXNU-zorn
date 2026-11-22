#!/usr/bin/env python3
"""Test admission comparison with synthetic stamps over archived DSI timings."""

import argparse
import base64
import json
from pathlib import Path
import re
import runpy
import subprocess
import sys


SCRIPTS = Path(__file__).resolve().parents[3]/'scripts'


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--pair', type=Path, required=True)
    parser.add_argument('--out', type=Path, required=True)
    args = parser.parse_args()
    args.out.mkdir(parents=True)
    sys.path.insert(0, str(SCRIPTS))
    base = runpy.run_path(str(SCRIPTS/'analyze-ios26-render-capture.py'))
    codec = runpy.run_path(str(SCRIPTS/'inspect-ios26-admission-timing.py'))
    capture = runpy.run_path(str(SCRIPTS/'check-ios26-render-window.py'))['full_capture']
    overlay = runpy.run_path(str(SCRIPTS/'check-ios26-render-capture.py'))['overlay']
    pair_raw = args.pair.read_bytes()
    pair = json.loads(pair_raw)
    history = base['pinned_json'](pair['historical_capture_record'])
    refs = history['capture']
    archived = base['read'](refs['serial']['path'], base['WIRE_LIMIT'])
    assert base['sha256'](archived) == refs['serial']['sha256']
    live = base['pinned_json'](refs['analysis'])['live_scanout']
    count = len(live['frames'])

    def fixture(version, delay, enabled=False, *, missing=False, field=True, prefix_only=False):
        tag = pair['comparison'][f'boot_tag_v{version}']
        prefix, tail = capture(archived, history['boot_tag'], tag, live, overlay)
        rows = []
        for i, row in enumerate(live['frames']):
            requested = row['queued_us']
            admitted = max(requested + delay, live['start_us']) if enabled and i else requested + delay
            assert 0 < requested <= admitted <= row['completed_us']
            stamp = admitted | (codec['EXTRA'] if enabled and i else 0)
            rows.append(codec['ROW'].pack(0, 0) if missing and i == 0 else codec['ROW'].pack(requested, stamp))
        if field:
            encoded = base64.b64encode(codec['HEADER'].pack(live['start_us'], count) + b''.join(rows))
            prefix, copies = re.subn(rb',ds381=[A-Za-z0-9+/=]+', lambda m: m[0]+codec['FIELD']+encoded, prefix)
            assert copies and all(len(line)+2 <= codec['LINE_LIMIT'] for line in prefix.split(b'\r\n'))
        return prefix if prefix_only else prefix + tail

    def write_capture(label, raw):
        out = args.out/f'{label}.raw'
        out.write_bytes(raw)
        return out

    def invoke(control, candidate, error=None, pair_path=args.pair):
        result = subprocess.run([sys.executable, '-B', str(SCRIPTS/'compare-ios26-admission-timing.py'),
                                 '--pair', str(pair_path), str(control), str(candidate)],
                                text=True, capture_output=True, timeout=15)
        if error is not None:
            assert result.returncode and error in result.stderr, result.stderr
            return result.stderr.strip()
        assert result.returncode == 0, result.stderr
        report = json.loads(result.stdout)
        assert report['pair_sha256'] == base['sha256'](pair_raw)
        assert not report['same_scene_verified'] and not report['recovery_verified']
        assert report['physical_screen_fps'] is None and not report['phone_access']
        return report

    control = write_capture('control-full', fixture(398, 1500))
    candidate = write_capture('candidate-full', fixture(397, 500, True))
    matched = invoke(control, candidate)
    assert all(matched[role]['admission_full_cross_checked'] for role in ('control', 'candidate'))
    assert matched['control']['fixed_250ms_admission']['completions'] == 7
    assert matched['candidate']['fixed_250ms_admission']['extra_slot'] == 6
    delta = matched['fixed_250ms_candidate_minus_control']
    assert delta['DSI_confirmed_completion_count'] == 0
    assert delta['delta_us']['request_to_admission']['p50_us'] == -1000
    assert delta['delta_us']['admission_to_DSI']['p50_us'] == 1000
    assert not any(delta['delta_us']['request_to_DSI'].values())

    early = invoke(control, write_capture('candidate-early', fixture(397, 500, True, prefix_only=True)))
    assert not early['candidate']['admission_full_cross_checked']
    assert early['fixed_250ms_candidate_minus_control'] == delta
    unusable = {}
    for label, raw in (('no-extra', fixture(397, 500)), ('missing-row', fixture(397, 500, True, missing=True)),
                       ('missing-field', fixture(397, 500, field=False))):
        row = invoke(control, write_capture(label, raw))
        assert row['fixed_250ms_candidate_minus_control'] is None
        unusable[label] = row['candidate']['fixed_250ms_admission']
    invalid_control = invoke(write_capture('bad-control', fixture(398, 500, True)), candidate,
                             error='Disabled control reports admission')
    invalid_identity = invoke(candidate, control, error='progress identity')
    pair['comparison']['software_refresh_hz'] = 60
    mismatch = args.out/'mismatched-refresh.json'
    mismatch.write_text(json.dumps(pair)+'\n')
    invalid_pair = invoke(control, candidate, error='different boot inputs', pair_path=mismatch)
    out = dict(passed=True, synthetic_admission_stamps=True, pair_sha256=matched['pair_sha256'],
               historical_capture=refs, matched=matched, early=early, withheld_delta=unusable,
               invalid_control=invalid_control, invalid_identity=invalid_identity,
               invalid_pair=invalid_pair, phone_access=False)
    (args.out/'result.json').write_text(json.dumps(out, indent=2)+'\n')
    print('PASS matched admission deltas, early CDC, missing data, disabled slot and swapped identity')


if __name__ == '__main__':
    main()
