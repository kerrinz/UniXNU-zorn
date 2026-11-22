#!/usr/bin/env python3
"""Match saved ScreenProbe v3 stderr to the run tag visible in the clip."""
import argparse
import hashlib
import json
from pathlib import Path
import re
import runpy
import subprocess


HERE = Path(__file__).resolve().parent
RUN_FIELD = re.compile(rb'( build=[0-9a-f]{32}) run=([0-9a-f]{8})(?= )')


def app_run(window_tools, raw, build_id):
    tags = []

    def extract(match):
        tags.append(match[2].decode('ascii'))
        return match[1]

    records = b'\n'.join(line for line in raw.splitlines() if line.startswith(b'ScreenProbe '))
    normalized = RUN_FIELD.sub(extract, records)
    require = window_tools['require']
    require(len(tags) == 3 and len(set(tags)) == 1 and 0 < int(tags[0], 16) < (1 << 30),
            'Expected one run tag across the three app records')
    window = window_tools['app_window'](normalized, build_id)
    require(window['submitted'] <= 2047, 'Measured frame ID exceeds the tagged protocol')
    return window, tags[0]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--pair', type=Path, default=HERE.parent / 'pair.json')
    parser.add_argument('--role', choices=('K80_arm64e', 'reference_arm64'), required=True)
    parser.add_argument('--log', type=Path, required=True)
    parser.add_argument('--rect', type=int, nargs=4, metavar=('X', 'Y', 'WIDTH', 'HEIGHT'), required=True)
    parser.add_argument('video', type=Path)
    args = parser.parse_args()
    try:
        window_tools = runpy.run_path(str(HERE / 'inspect-ios26-screen-probe-window.py'))
        read = window_tools['read']
        pair = json.loads(read(args.pair, 64 * 1024))
        window_tools['require'](pair['wire_version'] == 3, 'Expected a tagged application pair')
        build_id = window_tools['load_build'](pair, args.role)
        raw = read(args.log, 2 * 1024 * 1024)
        window, tag = app_run(window_tools, raw, build_id)
        decoder = runpy.run_path(str(HERE / 'inspect-ios26-screen-probe.py'))['inspect']
        video = decoder(args.video, args.rect)
        matching_tag = set(video['run_tags']) == {tag} and not video['counts']['order_violations']
        bracketed = window_tools['optical_consistency'](window, video)
        result = dict(role=args.role, application_log_sha256=hashlib.sha256(raw).hexdigest(),
                      application_window=window, application_run_tag=tag, optical_video=video,
                      matching_optical_run_tag=matching_tag, optical_markers_consistent=bracketed,
                      complete_app_log_with_matching_optical_brackets=(
                          matching_tag and bracketed and window['completed_measurement_and_marker']),
                      firmware_recovery_verified=False, physical_complete_panel_fps=None, phone_access=False)
    except (OSError, TypeError, ValueError, KeyError, subprocess.SubprocessError) as exc:
        parser.exit(1, f'{exc}\n')
    print(json.dumps(result, indent=2))


if __name__ == '__main__':
    main()
