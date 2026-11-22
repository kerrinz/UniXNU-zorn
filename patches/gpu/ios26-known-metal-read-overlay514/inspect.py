#!/usr/bin/env python3
"""Replay the retained Metal probe from a normalized current-build CDC capture."""
import base64
from pathlib import Path
import runpy

from inspect_ios26_frame293 import inspect_frames
from inspect_ios26_ft313 import inspect_progress
from inspect_ios26_metal_probe267 import assess_probe


SCRIPTS = Path(__file__).resolve().parents[3]/'scripts'


def inspect(raw, boot_tag, program_tag, schema, cadence):
    stage_parser = runpy.run_path(SCRIPTS/'inspect-ios26-stage408.py')
    scanout_parser = runpy.run_path(SCRIPTS/'inspect-ios26-sustained-scanout.py')
    admission_parser = runpy.run_path(SCRIPTS/'inspect-ios26-admission-timing.py')
    timing_parser = runpy.run_path(SCRIPTS/'analyze-ios26-render-capture.py')
    stage, unstaged = stage_parser['inspect'](raw, boot_tag, cadence)
    _, legacy = scanout_parser['inspect'](unstaged, boot_tag, cadence)
    count = stage['queue_admission_prefix']['progress_frames']
    if not count:
        raise ValueError('No same-boot Metal probe progress')
    normalized = timing_parser['without_early_field'](
        admission_parser['without_admission'](legacy, count), count)
    wire, _ = inspect_progress(normalized, boot_tag, program_tag, schema, early_touch=True)
    if wire['frame_count'] != count:
        raise ValueError('Metal probe progress count disagrees with the current wire')
    return summarize(wire, boot_tag, program_tag)


def summarize(wire, boot_tag, program_tag):
    probe = assess_probe(wire, program_tag)
    journal = wire['journal248']
    fixed_work = None
    fixed_work_error = None
    if journal['complete']:
        try:
            fixed_work = inspect_frames(base64.b64decode(journal['stderr_base64'], validate=True), program_tag)
        except ValueError as error:
            fixed_work_error = str(error)
    return dict(boot_tag=boot_tag, program_tag=program_tag, probe=probe, journal_complete=journal['complete'],
                journal_bytes=journal['received_bytes'], fixed_work=fixed_work, fixed_work_error=fixed_work_error,
                complete_client_lifecycle=wire['complete_client_lifecycle268'])
