#!/usr/bin/env python3
"""Replay the v426 Recovery archive, CDC prefix and sustained scanout summary."""

import argparse
import hashlib
import json
from pathlib import Path
import runpy

from inspect_ios26_early_dsi381 import LINE_START
from inspect_ios26_ft313 import SAMPLES, WIRE_LIMIT, inspect_progress
from inspect_ios26_gpu_bootstrap332 import inspect_page


SCRIPTS = Path(__file__).resolve().parent
PAGE = 4096


def digest(data):
    return hashlib.sha256(data).hexdigest()


def tools(name):
    return runpy.run_path(str(SCRIPTS/name))


def decode_serial(raw, tag, program_tag, schema, expected_te=1):
    if not raw.startswith(LINE_START):
        raise ValueError('No framed K80 CDC prefix')
    stage, unstaged = tools('inspect-ios26-stage408.py')['inspect'](raw, tag, expected_te)
    _, legacy = tools('inspect-ios26-sustained-scanout.py')['inspect'](unstaged, tag, expected_te)
    count = stage['queue_admission_prefix']['progress_frames']
    if not count:
        raise ValueError('No complete same-boot CDC progress frame')
    without_admission = tools('inspect-ios26-admission-timing.py')['without_admission']
    without_dsi = tools('analyze-ios26-render-capture.py')['without_early_field']
    payload = without_dsi(without_admission(legacy, count), count)
    end = 0
    for _ in range(count):
        end = payload.index(b'\r\n', end) + 2
    prefix = payload[:end]
    early, _ = inspect_progress(prefix, tag, program_tag, schema, early_touch=True)
    pre_gpu = early['frames'][:3]
    if (early['frame_count'] != count or not early['checkpoint_precedes_gpu_board']
            or any(frame['state'] for frame in pre_gpu)):
        raise ValueError('Early CDC count or pre-GPU checkpoint differs')
    full, trailing_error = None, None
    if end < len(payload):
        try:
            full, _ = inspect_progress(payload, tag, program_tag, schema, early_touch=True)
        except ValueError as error:
            trailing_error = str(error)
    terminal = full['terminal236'] if full is not None else None
    frame = early['frames'][-1]
    return dict(bytes=len(raw), sha256=digest(raw), progress_frames=count,
                pre_gpu_progress_frames=len(pre_gpu), worker_state=frame['state'],
                worker_result=frame['smr'] if frame['state'] == 3 else None,
                known_task_complete=early['kernel_known_task_complete266'],
                known_task=early['last_kernel_known_task266'],
                sustained_DSI=stage['sustained_summary'], staging=stage['stage_summary'],
                complete_physical_observer=bool(full and full['transport_frames_valid']
                                                and full['manual_observation_completed277']
                                                and len(full['physical313']) == SAMPLES
                                                and not terminal['partial_bytes']),
                terminal=terminal, trailing_parse_error=trailing_error,
                physical_screen_fps=None)


def analyze(preparation, runner_exit):
    scope = Path(preparation)
    trial = scope/'trial'
    archive_tools = tools('analyze-ios26-ft-capture.py')
    read, read_json, require = (archive_tools[key] for key in ('read','json_record','require'))
    bundle = read_json(scope/'bundle.json')
    pins = bundle['pins']

    def checked_json(role):
        row = pins[role]
        data = read(Path(row['archive']), 2 * 1024**2)
        require(digest(data) == row['sha256'], f'Reviewed {role} archive changed')
        return json.loads(data)

    identity = checked_json('record_identity')
    preflight = checked_json('preflight')
    tag = identity['run_id']
    require(preflight['version'] == 426 and preflight['boot_tag'] == tag
            and preflight['live_te'] == 1 and bundle['serial'] == '92988a43'
            and bundle['slot'] == 'a' and bundle['retries'] == 0 and bundle['adb_server_port'] == 5037
            and pins['boot']['sha256'] == identity['boot_sha256'] == preflight['inputs']['boot']['sha256'],
            'Exact v426 trial identity differs')
    inherited = preflight['inputs']['retained_package']
    retained = read(Path(inherited['path']), 2 * 1024**2)
    require(digest(retained) == inherited['sha256'], 'Retained observer metadata changed')
    parent = json.loads(retained)
    schema = parent['physical_observer_wire_schema']
    program = parent['artifact_identity']['application_probe_run_id']
    require(parent['version'] == 371 and schema == 370, 'Unexpected retained observer wire format')

    result = dict(boot_tag=tag, boot_sha256=identity['boot_sha256'], scope=bundle['scope'],
                  recovery=None, recovery_error=None, fresh_native_checkpoint=None,
                  native_checkpoint_error=None, cdc=None, cdc_error=None,
                  physical_screen_fps=None, liquid_glass_verified=False, offline_archive_only=True)
    try:
        result['recovery'] = archive_tools['checked_recovery'](trial, bundle, {'boot':pins['boot']}, runner_exit)
    except (KeyError, OSError, TypeError, ValueError) as error:
        result['recovery_error'] = str(error)
    try:
        before, after = (read(trial/(phase+'-log.bin'), PAGE) for phase in ('before','after'))
        result['fresh_native_checkpoint'] = inspect_page(after, bytes.fromhex(tag), before)
    except (OSError, TypeError, ValueError) as error:
        result['native_checkpoint_error'] = str(error)
    try:
        receipt = read_json(trial/'serial-receipt.json')
        require(receipt['boot_tag'] == tag and receipt.get('ended') is True and not receipt['errors']
                and receipt.get('port','').startswith('/dev/cu.usbmodem'),
                'Exact CDC receiver did not complete its capture')
        result['cdc'] = decode_serial(read(trial/'cdc.raw', WIRE_LIMIT), tag, program, schema)
    except (KeyError, OSError, TypeError, ValueError) as error:
        result['cdc_error'] = str(error)
    return result


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('scope', type=Path)
    parser.add_argument('--runner-exit', required=True, type=int)
    args = parser.parse_args()
    try:
        result = analyze(args.scope, args.runner_exit)
    except (KeyError, OSError, TypeError, ValueError) as error:
        parser.exit(1, f'{error}\n')
    print(json.dumps(result, indent=2))


if __name__ == '__main__':
    main()
