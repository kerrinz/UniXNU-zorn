#!/usr/bin/env python3
"""Compare the K80 staged and direct scanout paths from exact-boot CDC."""

import argparse
import json
from pathlib import Path
import runpy

from inspect_ios26_gpu_progress236 import WIRE_LIMIT


HERE = Path(__file__).resolve().parent


def replay(inspect, path, tag, enabled, cadence):
    with path.open('rb') as stream:
        report, _ = inspect(stream.read(WIRE_LIMIT + 1), tag, cadence)
    stage, session = report['stage_summary'], report['sustained_summary']
    if stage is None or stage['requested'] != enabled:
        raise ValueError('Stage mode is missing or differs from the expected boot')
    if not session['completed'] or session['result'] != 'restored' or session['attempt_limit_reached']:
        raise ValueError('DSI summary did not complete the full restored observation window')
    if enabled and not stage['staged_DSI_completions']:
        raise ValueError('Enabled run completed no staged DSI frames')
    return {
        'boot_tag': report['boot_tag'],
        'raw_sha256': report['raw_sha256'],
        'sustained_summary': session,
        'stage_summary': stage,
    }


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('enabled_cdc', type=Path)
    parser.add_argument('disabled_cdc', type=Path)
    parser.add_argument('--enabled-tag', required=True)
    parser.add_argument('--disabled-tag', required=True)
    parser.add_argument('--te', type=int, choices=(1, 2), default=1)
    args = parser.parse_args()
    try:
        if args.enabled_tag == args.disabled_tag:
            raise ValueError('Expected two distinct boot IDs')
        inspect = runpy.run_path(str(HERE/'inspect-ios26-stage408.py'))['inspect']
        enabled = replay(inspect, args.enabled_cdc, args.enabled_tag, True, args.te)
        disabled = replay(inspect, args.disabled_cdc, args.disabled_tag, False, args.te)
    except (OSError, TypeError, ValueError, KeyError) as error:
        parser.exit(1, f'{error}\n')
    rate = 'DSI_completions_per_active_second'
    print(json.dumps({
        'cadence_TE': args.te,
        'enabled': enabled,
        'disabled': disabled,
        'whole_window_DSI_completion_rate_difference':
            enabled['sustained_summary'][rate] - disabled['sustained_summary'][rate],
        'same_scene_verified': False,
        'OS_recovery_verified': False,
        'physical_screen_fps': None,
    }, indent=2))


if __name__ == '__main__':
    main()
