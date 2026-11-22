#!/usr/bin/env python3
"""Replay render timing from a saved CDC capture and a pinned release review."""

import argparse
import hashlib
import json
from pathlib import Path

from inspect_ios26_early_dsi381 import FIELD, LINE_START, inspect as inspect_early
from inspect_ios26_ft313 import SAMPLES, WIRE_LIMIT, inspect_progress
from inspect_ios26_scanout_timing import latency_percentiles, scanout_prefix


WINDOW_US = 250_000
REVIEWED_VERSIONS = (383, 384, 385, 386, 387)


def require(condition, message):
    if not condition:
        raise ValueError(message)


def read(path, limit):
    path = Path(path)
    require(not path.is_symlink() and path.is_file(), f'Regular archived file required: {path}')
    with path.open('rb') as stream:
        data = stream.read(limit + 1)
    require(len(data) <= limit, f'Archived file exceeds its bound: {path}')
    return data


def sha256(data):
    return hashlib.sha256(data).hexdigest()


def pinned_json(pin):
    data = read(pin['path'], 2 * 1024 * 1024)
    require(sha256(data) == pin['sha256'] and len(data) == pin.get('bytes', len(data)),
            f'Reviewed record digest or size differs: {pin["path"]}')
    value = json.loads(data)
    require(isinstance(value, dict), 'Reviewed record must be a JSON object')
    return value


def capture_identity(preflight, version):
    review_pin = preflight['release_artifact_reviews'][f'v{version}']
    review = pinned_json(review_pin)
    inputs = review['inputs']
    candidate = pinned_json(inputs['candidate_record'])
    parent = pinned_json(inputs['retained_package'])
    identity = parent['artifact_identity']
    tag = review['boot_tag']
    window = review['evidence_window']
    require(version == review['version'] == candidate['version']
            and tag == candidate['boot_tag'] == preflight['comparison'][f'boot_tag_v{version}']
            and review['live_te'] == candidate['live_te'] == preflight['comparison']['matched_live_TEs'] == 1
            and inputs['boot']['sha256'] == candidate['boot']['sha256']
            and parent['version'] == 371 and parent['physical_observer_wire_schema'] == 370
            and parent['run_id'] == identity['run_id'] and identity['run_id'] != tag
            and window['expected_cdc_field'] == 'ds381' and window['fixed_comparison_us'] == WINDOW_US,
            'Expected the reviewed single-TE release and inherited CDC schema')
    if version in (386, 387):
        require(preflight['comparison']['software_defaults_hz'][f'v{version}'] == candidate['mode_default_hz'] == 120,
                f'Expected the v{version} nominal software refresh setting')
    if version == 387:
        control_review = pinned_json(preflight['release_artifact_reviews']['v386'])
        control = pinned_json(control_review['inputs']['candidate_record'])
        require(
            preflight['control_version'] == control_review['version'] == control['version'] == 386
            and preflight['candidate_version'] == 387
            and control_review['boot_tag'] == control['boot_tag'] == preflight['comparison']['boot_tag_v386']
            and control_review['live_te'] == control['live_te'] == review['live_te']
            and preflight['comparison']['software_defaults_hz']['v386'] == control['mode_default_hz'] == 120
            and control_review['inputs']['boot']['sha256'] == control['boot']['sha256'] != inputs['boot']['sha256']
            and candidate['baseline']['sha256'] == control_review['inputs']['candidate_record']['sha256']
            and all(review[key] == control_review[key] for key in
                    ('root_layout', 'root_image', 'native', 'reviewed_MENU', 'evidence_window', 'trial_limits'))
            and all(inputs[key]['sha256'] == control_review['inputs'][key]['sha256'] for key in
                    ('FD', 'manager', 'loader', 'ADT', 'retained_package', 'storage_descriptor', 'cadence_recipe')),
            'Expected v387 and its exact v386 control to share the same 120 Hz presentation inputs')
    return dict(version=version, boot_tag=tag, live_te=review['live_te'],
                program_tag=identity['application_probe_run_id'],
                wire_schema=parent['physical_observer_wire_schema'],
                boot_sha256=inputs['boot']['sha256'], artifact_review_sha256=review_pin['sha256'])


def without_early_field(raw, count):
    """Remove the already-validated extension before passing progress to the old parser."""
    cursor = 0
    progress = []
    for _ in range(count):
        end = raw.index(b'\r\n', cursor)
        line = raw[cursor:end]
        head, marker, suffix = line.partition(FIELD)
        if marker:
            _, delimiter, rest = suffix.partition(b',')
            line = head + delimiter + rest
        progress.append(line + b'\r\n')
        cursor = end + 2
    return b''.join(progress) + raw[cursor:]


def phase_timings(live):
    completed_phases = (phase for phase in live['attempt_phases'] if phase['completed'])
    end = live['start_us'] + WINDOW_US
    pairs = [(frame, phase) for frame, phase in zip(live['frames'], completed_phases, strict=True)
             if frame['completed_us'] <= end]
    result = dict(matched_completed_swaps=len(pairs))
    for name, group in (('all_completed', pairs), ('GPU_completed', [pair for pair in pairs if pair[1]['gpu']])):
        result[name] = dict(
            completed=len(group),
            producer_and_issuer_wait=latency_percentiles([
                phase['durations_us']['producer_and_issuer_wait_us'] for _, phase in group
                if phase['durations_us'] is not None]),
            surface_cache_acquire=latency_percentiles([
                phase['durations_us']['surface_cache_acquire_us'] for _, phase in group
                if phase['durations_us'] is not None]),
            CPU_copy=latency_percentiles([
                phase['durations_us']['CPU_copy_us'] for _, phase in group
                if phase['durations_us'] is not None]),
            program_to_DSI=latency_percentiles([
                frame['program_to_DSI_us'] for frame, _ in group if frame['program_to_DSI_us'] is not None]),
        )
    return result


def replay(raw, identity):
    tag, te = identity['boot_tag'], identity['live_te']
    require(raw.startswith(LINE_START) and len(raw) <= WIRE_LIMIT, 'Expected an archived CDC progress stream')
    early = inspect_early(raw, tag, te)
    require(early['progress_frames'], 'No complete CDC progress record')
    clean = without_early_field(raw, early['progress_frames'])
    serial, _ = inspect_progress(clean, tag, identity['program_tag'], identity['wire_schema'], early_touch=True)
    observers = serial['physical313']
    live = observers[0].get('panel_timing', {}).get('live_scanout') if observers else None
    if live is not None and early['early_DSI'] is not None:
        early = inspect_early(raw, tag, te, full=dict(boot_tag=tag, live_scanout=live))
    full_window = (scanout_prefix(live, WINDOW_US, [frame for frame in live['frames']
                                                   if frame['completed_us'] <= live['stop_us']])
                   if live is not None else None)
    terminal = serial['terminal236']
    complete = bool(serial['transport_frames_valid'] and serial['manual_observation_completed277']
                    and len(observers) == SAMPLES and not terminal['partial_bytes'])
    phases = (phase_timings(live) if complete and not terminal['packet_complete']
              and full_window is not None else None)
    session = (dict(result=live['result'], attempts=live['attempts'],
                    seeded_layer_copies=live['seeded_copies']) if live is not None else None)
    return dict(identity=identity, CDC=dict(bytes=len(raw), sha256=sha256(raw)),
                observation_packets_complete=complete, terminal_panic_observed=terminal['packet_complete'],
                early=early, full_scanout_session=session, full_fixed_250ms=full_window,
                fixed_250ms_phases=phases, recovery_verified=False,
                same_scene_verified=False, physical_screen_fps=None, phone_access=False)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--preflight', required=True, type=Path)
    parser.add_argument('--version', required=True, type=int, choices=REVIEWED_VERSIONS)
    parser.add_argument('capture', type=Path)
    args = parser.parse_args()
    try:
        record = json.loads(read(args.preflight, 2 * 1024 * 1024))
        result = replay(read(args.capture, WIRE_LIMIT), capture_identity(record, args.version))
    except (OSError, ValueError, KeyError, TypeError) as error:
        parser.exit(1, f'{error}\n')
    print(json.dumps(result, indent=2))


if __name__ == '__main__':
    main()
