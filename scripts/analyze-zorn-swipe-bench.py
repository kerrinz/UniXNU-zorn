#!/usr/bin/env python3
"""Validate one K80 virtual HID run per CDC log. No inference of foreground UI."""
import argparse
import json
from pathlib import Path
import re

PHASE = ('home', 'left', 'right', 'notification', 'control')
STATUS = ('ok', 'no_client', 'physical_touch', 'thermal', 'display', 'late',
          'dispatch', 'no_frames', 'start_failed')
PLAN = (0,) + (1, 2, 3, 4) * 3
ROW = re.compile(r'K80 SWIPE id=(\d+) p=(\d+) rc=(\d+) at=(\d+) ms=(\d+) n=(\d+) late=(\d+) '
                 r'raw=([0-9a-f]+)/([0-9a-f]+) temp=(\d+)/(\d+) load=(\d+)/(\d+)/(\d+) '
                 r'drag=(\d+)/(\d+)/(\d+)/(\d+)/(\d+)/(\d+)/(\d+)/(\d+)(?: parts=(\d+))?\s*$')

LOCK = re.compile(r'K80 SWLOCK at=(\d+) done=(\d+) rc=(\d+) sent=([01]) lit=(-?\d+)/(-?\d+)/(-?\d+) copies5s=(-?\d+)\s*$')
SUPPLY = ('matched', 'before_first_us', 'between_us', 'after_last_us', 'unmatched_us')
RETIRE = ('pending_us', 'retired_us', 'unknown_us')
CP = ('before_observation_us', 'after_observation_us', 'unseen_us')
STAGES = ('pairs', 'us', 'supply_us', 'admission_us', 'head_us', 'lease_us', 'copy_us',
          'clear_overlap_us', 'missing_pairs')
ADMIT = ('setup_us', 'capture_us', 'swap_lock_us', 'slot_us', 'retain_us', 'unmapped_us')
UPSTREAM = ('before_submit_us', 'before_cp_us', 'after_cp_us', 'no_cp_us', 'unmapped_us')
SCAN = re.compile(r' over8=(\d+) scan=(\d+)/(\d+)/(\d+)/(\d+)/(\d+)/(\d+)/(\d+)(?: supply=(\d+)/(\d+)/(\d+)/(\d+)/(\d+)(?: retire=(\d+)/(\d+)/(\d+)(?: cp=(\d+)/(\d+)/(\d+)(?: stages=(\d+)/(\d+)/(\d+)/(\d+)/(\d+)/(\d+)/(\d+)/(\d+)/(\d+)(?: path=(\d+)/(\d+)/(\d+)/(\d+)/(\d+)/(\d+)/(\d+)/(\d+)/(\d+)/(\d+)/(\d+))?)?)?)?)?\s*$')
CHAIN_GROUPS = ('uncaptured', 'captured')
CHAIN_FIELDS = ('pairs', 'same_submit_thread', 'gap_us', 'wait_ok', 'wait_on_next_thread', 'to_wait_us', 'after_wait_us')
CHAIN = re.compile(r' chain=' + '/'.join([r'(\d+)'] * (len(CHAIN_FIELDS) * len(CHAIN_GROUPS))) + r'\s*$')
ROUTE_GROUPS = CHAIN_GROUPS + ('different',)
ROUTE_FIELDS = ('matched', 'early', 'before_entry_us', 'prelock_us', 'serial_us', 'context_us',
                'issue_us', 'unknown_us', 'to_cp_us', 'stored_before_entry', 'after_store_us')
ROUTE = re.compile(r' route=' + '/'.join([r'(\d+)'] * (len(ROUTE_FIELDS) * len(ROUTE_GROUPS))) + r'\s*$')
CLOCK_FIELDS = ('sent', 'failed', 'late_us', 'late_period', 'between', 'before_notify_us',
                'after_notify_us', 'no_notify', 'no_notify_us', 'gate_samples', 'setup_us',
                'app_serial_us', 'checks_us', 'restore_us', 'select_us')
CLOCK = re.compile(r' clock=' + '/'.join([r'(\d+)'] * len(CLOCK_FIELDS)) + r'\s*$')
STREAM_FIELDS = ('samples', 'calls', 'legacy', 'peers', 'skipped', 'restore_routes_us',
                 'select_routes_us', 'before_routes_us', 'walk_us', 'after_routes_us',
                 'other_restore_us', 'other_select_us', 'unknown')
STREAM = re.compile(r' stream=' + '/'.join([r'(\d+)'] * len(STREAM_FIELDS)) + r'\s*$')
DIRECT = re.compile(r' direct=(\d+)\s*$')
ROTATION_FIELDS = ('outside_six', 'immediate', 'two', 'three', 'four_to_six', 'unknown', 'wrapped', 'prohibited')
JOB_FIELDS = ('unpaired', 'same', 'different', 'multi_ib', 'same_seen', 'different_seen', 'same_gap_us', 'different_gap_us')
OCTET = '/'.join([r'(\d+)'] * 8)
ROTATION = re.compile(r' rotate=' + OCTET + r' jobs=' + OCTET + r'\s*$')
LAYOUT_FIELDS = ('layers', 'format', 'size_stride', 'tiled', 'region', 'unknown', 'full', 'default_rect')
LAYOUT = re.compile(r' layout=(\d+)/(\d+)/(\d+)/(\d+)/(\d+)/(\d+)/(\d+)/(\d+)\s*$')
SCAN_FIELDS = ('pairs', 'us', 'scans', 'same', 'adjacent', 'producer_gap_us', 'failures')
PEAK = ('peak_accepted', 'peak_busy', 'peak_failed')
SURFACE = ('attempts', 'unknown', 'no_import', 'older', 'newer', 'exact', 'retired', 'tail_equal',
           'one_map', 'many_maps', 'unmatched_import', 'several_targets', 'duplicate')
SURFACE_FIELDS = tuple('surface_' + k for k in SURFACE)
DPU_FIELDS = ('dpu_unavailable', 'dpu_sampled', 'dpu_mismatch', 'dpu_pending', 'dpu_ctl_done',
              'dpu_dsi_done', 'dpu_dsi_error', 'dpu_busy', 'dpu_crossed')
SCOPE_FIELDS = ('scope_missing', 'scope_legacy', 'scope_empty', 'scope_unresolved',
                'scope_multiple', 'scope_other', 'scope_matched')
PART = re.compile(r'K80 SWPART id=(\d+) leg=(\d+) ms=(\d+) ok=(\d+) drag=(\d+)/(\d+)/(\d+)/(\d+)/(\d+) '
                  r'load=(\d+)/(\d+)/(\d+) sub=(\d+)/(\d+) cost=(\d+)/(\d+)/(\d+)/(\d+) '
                  r'retry=(\d+)/(\d+)/(\d+)/(\d+)/(\d+)(?: fv=(\d+))?(?: wait=(\d+)/(\d+)/(\d+)(?: poll=(\d+)/(\d+)/(\d+)/(\d+)/(\d+)/(\d+))?'
                  r'(?: app=(\d+)/(\d+)/(\d+)/(\d+)/(\d+)/(\d+)/(\d+)/(\d+)/(\d+)/(\d+)/(\d+)/(\d+)(?: move=(\d+)/(\d+)/(\d+)/(\d+)/(\d+)/(\d+)'
                  r'(?: drain=(\d+)/(\d+)/(\d+)/(\d+)/(\d+)/(\d+)/(\d+)/(\d+)/(\d+)/(\d+)'
                  r'(?: owner=(\d+)/(\d+)/(\d+)/(\d+)/(\d+)/(\d+)/(\d+)(?: probe=(\d+)/(\d+)/(\d+)/(\d+)(?: irqstep=(\d+)/(\d+)/(\d+)'
                  r'(?: shadow=(\d+)/(\d+)/(\d+)/(\d+)/(\d+)/(\d+)/(\d+)/(\d+)/(\d+)/(\d+)/(\d+)/(\d+)(?: window=(\d+)/(\d+)/(\d+)/(\d+)/(\d+)(?: peak=(\d+)/(\d+)/(\d+))?(?: surface=(\d+)/(\d+)/(\d+)/(\d+)/(\d+)/(\d+)/(\d+)/(\d+)/(\d+)/(\d+)/(\d+)/(\d+)/(\d+)(?: dpu=(\d+)/(\d+)/(\d+)/(\d+)/(\d+)/(\d+)/(\d+)/(\d+)/(\d+)(?: scope=(\d+)/(\d+)/(\d+)/(\d+)/(\d+)/(\d+)/(\d+))?)?)?)?)?)?)?)?)?)?)?)?\s*$')
RETRY = ('issuer_us', 'startup_us', 'cpu_state_us', 'submission_us', 'fence_us')
COST = ('queue_us', 'lease_us', 'show_us') + RETRY
WAITS = ('no_block', 'other_return', 'timed_out')
POLL = ('short_retry', 'short_copy', 'long_retry', 'long_copy', 'other_timeout', 'extended')
APP_GROUPS = ('fixed', 'adaptive')
APP_KEYS = ('calls', 'blocks', 'timers', 'extended', 'timer_ready', 'wall_us')
APP_FIELDS = tuple(f'{group}_{key}' for group in APP_GROUPS for key in APP_KEYS)
MOVE_GROUPS = ('hint', 'drain')
MOVE = tuple(f'{g}_{k}' for g in MOVE_GROUPS for k in ('calls', 'us', 'over200'))
DRAIN_STAGES = ('app_us', 'runtime_us', 'idle_us', 'other_us')
DRAIN_OPS = ('submit_op', 'map_op', 'other_op')
DRAIN_FIELDS = DRAIN_STAGES + tuple(f'{op}_{k}' for op in DRAIN_OPS for k in ('calls', 'us'))
OWNER = ('ring_calls', 'ring_us', 'delay_calls', 'delay_us', 'first_ready', 'release_calls', 'release_us')
PROBE = ('selected_calls', 'entered_calls', 'invalid_calls', 'invalid_app_us')
IRQ_STEP = ('irq_sleeps', 'timer_wakes', 'long_sleeps')
WINDOW = ('window_calls', 'window_us', 'window_sleeps', 'window_timers', 'window_captures')
SHADOW_GROUPS = ('absent', 'same', 'advanced', 'expired', 'failed', 'regressed')
SHADOW = tuple(f'shadow_{g}_{k}' for g in SHADOW_GROUPS for k in ('calls', 'us'))
PART_FIELDS = ('id', 'leg', 'ms', 'ok', 'intervals', 'us', 'over16', 'long', 'max_us',
               'xo_us', 'busy_us', 'top_us', 'submits', 'submit_us', 'frames') + COST + ('frame_votes',) + WAITS + POLL + APP_FIELDS + MOVE + DRAIN_FIELDS + OWNER + PROBE + IRQ_STEP + SHADOW + WINDOW + PEAK + SURFACE_FIELDS + DPU_FIELDS + SCOPE_FIELDS


def app_metrics(parts):
    if not parts or parts[0]['fixed_calls'] is None:
        return None
    groups = {}
    for group in APP_GROUPS:
        stats = {k: sum(p[f'{group}_{k}'] for p in parts) for k in APP_KEYS}
        calls = stats['calls']
        for k in ('blocks', 'timers', 'wall_us'):
            stats[k + '_per_call'] = round(stats[k] / calls, 3) if calls else None
        groups[group] = stats
    return groups


def handover_metrics(parts):
    if not parts or parts[0]['hint_calls'] is None:
        return None
    stats = {k: sum(p[k] for p in parts) for k in MOVE}
    for g in MOVE_GROUPS:
        calls = stats[g + '_calls']
        stats[g + '_us_per_call'] = round(stats[g + '_us'] / calls, 3) if calls else None
    if parts[0]['app_us'] is not None:
        detail = {k: sum(p[k] for p in parts) for k in DRAIN_FIELDS}
        us = stats['drain_us']
        detail['share_pct'] = {k: round(100 * detail[k] / us, 2) if us else None
                               for k in DRAIN_STAGES}
        for op in DRAIN_OPS:
            calls = detail[op + '_calls']
            detail[op + '_us_per_call'] = round(detail[op + '_us'] / calls, 3) if calls else None
        if parts[0]['ring_calls'] is not None:
            owner = {k: sum(p[k] for p in parts) for k in OWNER}
            owner['other_us'] = detail['app_us'] - owner['ring_us'] - owner['release_us']
            owner['ring_outside_delay_us'] = owner['ring_us'] - owner['delay_us']
            owner['first_ready_pct'] = (round(100 * owner['first_ready'] / owner['ring_calls'], 2)
                                        if owner['ring_calls'] else None)
            owner['coverage'] = 'unverified' if owner['ring_calls'] else 'unavailable'
            if parts[0]['selected_calls'] is not None:
                owner.update({k: sum(p[k] for p in parts) for k in PROBE})
                if owner['invalid_calls']:
                    owner['coverage'] = 'incomplete'
                    owner['other_us'] = None
                    owner['first_ready_pct'] = None
                elif owner['selected_calls']:
                    owner['coverage'] = 'complete' if owner['ring_calls'] else 'no_ring_wait'
            if parts[0]['irq_sleeps'] is not None:
                owner.update({k: sum(p[k] for p in parts) for k in IRQ_STEP})
            detail['owner'] = owner
        stats['drain_detail'] = detail
    if parts[0][WINDOW[0]] is not None:
        stats['issuer_window'] = {k.removeprefix('window_'): sum(p[k] for p in parts) for k in WINDOW}
    if parts[0][SHADOW[0]] is not None:
        shadow = {}
        for group in SHADOW_GROUPS:
            calls, us = (sum(p[f'shadow_{group}_{k}'] for p in parts) for k in ('calls', 'us'))
            shadow[group] = dict(calls=calls, us=us, mean_us=round(us / calls, 2) if calls else None)
        calls = sum(item['calls'] for item in shadow.values())
        us = sum(item['us'] for item in shadow.values())
        stats['capture_shadow'] = dict(groups=shadow, calls=calls, us=us,
            same_time_pct=round(100 * shadow['same']['us'] / us, 2) if us else None)
    return stats


def valid_xo_window(row):
    return (700 * row['ms'] <= row['xo_us'] <= 1100 * row['ms'] and
            max(row['busy_us'], row['top_us']) <= row['xo_us'])


def gpu_window(rows, frames):
    # XO samples can straddle gesture boundaries. Report the actual span,
    # including overshoot. Never extrapolate missing ticks or attribute
    # concurrent GPU work to a particular drawable.
    wall = 1000 * sum(r['ms'] for r in rows)
    span = sum(r['xo_us'] for r in rows)
    usable = frames and all(valid_xo_window(r) and not (r.get('direct') or r.get('mixed_output'))
                            for r in rows)
    return dict(xo_wall_pct=round(100 * span / wall, 2) if wall else None,
                sampled_busy_us_per_copy=round(sum(r['busy_us'] for r in rows) / frames, 2)
                if usable else None)


def surface_metrics(parts):
    if not parts or parts[0][SURFACE_FIELDS[0]] is None:
        return None
    # Independent relaxed counters can straddle a leg boundary. Report any
    # skew explicitly. An exact match is never a producer write receipt.
    result = {k: sum(p['surface_' + k] or 0 for p in parts) for k in SURFACE}
    if parts[0][DPU_FIELDS[0]] is not None:
        result['dpu'] = {k[4:]: sum(p[k] or 0 for p in parts) for k in DPU_FIELDS}
    if parts[0][SCOPE_FIELDS[0]] is not None:
        result['scope'] = {k[6:]: sum(p[k] or 0 for p in parts) for k in SCOPE_FIELDS}
    result['sample_skew'] = result['attempts'] - sum(result[k] for k in SURFACE[1:6])
    return result


def peak_metrics(parts):
    if not parts or parts[0][PEAK[0]] is None:
        return None
    # Only votes advanced by the shorter hold. Count outcomes after the
    # HFI call returns. As with other counters a call can cross a boundary.
    return {k.removeprefix('peak_'): sum(p[k] for p in parts) for k in PEAK}


def part_metrics(parts):
    def total(key):
        return sum(p[key] for p in parts)
    n, frames, submits = total('intervals'), total('frames'), total('submits')
    measured = [p for p in parts if valid_xo_window(p)]
    span = sum(p['xo_us'] for p in measured)
    waits = None
    if parts[0]['timed_out'] is not None:
        waits = {key: total(key) for key in WAITS}
        if parts[0]['extended'] is not None:
            waits.update({key: total(key) for key in POLL})
        blocked = waits['other_return'] + waits['timed_out']
        waits['timeout_pct_of_blocks'] = round(100 * waits['timed_out'] / blocked, 2) if blocked else None
        waits['timeouts_per_copy'] = (None if any(p.get('mixed_output') for p in parts)
                                      else round(waits['timed_out'] / frames, 3))
    return dict(**gpu_window(parts, frames), peak_votes=peak_metrics(parts), surface_audit=surface_metrics(parts),
                progress_waits=waits, app_waits=app_metrics(parts), handover=handover_metrics(parts),
                wall_fps=round(1000 * frames / total('ms'), 2), frame_votes=total('frame_votes') if parts[0]['frame_votes'] is not None else None,
                runs=len(parts), intervals=n, fps=round(n * 1e6 / total('us'), 2),
                long_pct=round(100 * total('long') / n, 2), max_us=max(p['max_us'] for p in parts),
                coverage_pct=round(total('us') / (10 * total('ms')), 2), frames=frames, submits=submits,
                submits_per_frame=round(submits / frames, 3),
                mean_submit_us=round(total('submit_us') / submits, 2) if submits else None,
                per_frame={key: round(total(key) / frames, 2) for key in COST}, xo_runs=len(measured),
                busy_pct=round(100 * sum(p['busy_us'] for p in measured) / span, 2) if span else None,
                top_pct=round(100 * sum(p['top_us'] for p in measured) / span, 2) if span else None)


def check_parts(row, errors):
    idx, parts = row['id'], row['parts']
    vertical = row['phase'] in ('notification', 'control')
    if len(parts) != (2 if vertical else 1):
        errors.append(f'{idx}:parts')
        return
    for leg, p in enumerate(parts):
        p['name'] = row['phase'] + (('_down', '_up')[leg] if vertical else '')
        n, us, ms, worst = (p[key] for key in ('intervals', 'us', 'ms', 'max_us'))
        if p[SURFACE_FIELDS[0]] is not None:
            samples = [p[k] for k in SURFACE_FIELDS]
            if (max(samples) > 0xffffffff or samples[0] > ms + 1 or
                    abs(samples[0] - sum(samples[1:6])) > 1 or
                    samples[8] + samples[9] > samples[0] + 1 or
                    max(samples[6:8] + samples[10:]) > samples[5] + 1):
                errors.append(f'{idx}:surface_audit')
            if p[DPU_FIELDS[0]] is not None:
                dpu = [p[k] for k in DPU_FIELDS]
                if (max(dpu) > 0xffffffff or abs(sum(dpu[:2]) - samples[0]) > 1 or
                        max(dpu[2:]) > dpu[1] + 1):
                    errors.append(f'{idx}:dpu_probe')
                if p[SCOPE_FIELDS[0]] is not None:
                    scope = [p[k] for k in SCOPE_FIELDS]
                    if max(scope) > 0xffffffff or abs(sum(scope) - samples[0]) > 1:
                        errors.append(f'{idx}:scope')
        if p['hint_calls'] is not None:
            for g in MOVE_GROUPS:
                calls, elapsed, slow = (p[g + k] for k in ('_calls', '_us', '_over200'))
                if (max(calls, elapsed, slow) > 0xffffffff or slow > calls or
                        (not calls and elapsed) or elapsed < 201 * slow):
                    errors.append(f'{idx}:handover_{g}')
        if p['app_us'] is not None:
            if (any(p[k] > 0xffffffff for k in DRAIN_FIELDS) or
                    sum(p[k] for k in DRAIN_STAGES) != p['drain_us'] or
                    sum(p[k + '_calls'] for k in DRAIN_OPS) != p['drain_calls'] or
                    sum(p[k + '_us'] for k in DRAIN_OPS) != p['drain_us'] or
                    any(not p[k + '_calls'] and p[k + '_us'] for k in DRAIN_OPS)):
                errors.append(f'{idx}:drain_totals')
        if p['ring_calls'] is not None:
            if (any(p[k] > 0xffffffff for k in OWNER) or
                    p['ring_us'] + p['release_us'] > p['app_us'] or p['delay_us'] > p['ring_us'] or
                    max(p['first_ready'], p['release_calls']) > p['ring_calls'] or
                    p['release_calls'] > p['first_ready'] + p['delay_calls'] or
                    (not p['ring_calls'] and (p['delay_calls'] or p['ring_us'])) or
                    (not p['release_calls'] and p['release_us']) or
                    (not p['delay_calls'] and p['delay_us'])):
                errors.append(f'{idx}:owner_totals')
        if p['selected_calls'] is not None:
            selected, entered, invalid, excluded = (p[k] for k in PROBE)
            if (max(selected, entered, invalid, excluded) > 0xffffffff or
                    not entered <= selected <= p['drain_calls'] or
                    not selected - entered <= invalid <= selected or
                    (not invalid and excluded) or (not selected and p['app_us']) or
                    (selected == invalid and p['ring_calls']) or
                    excluded + p['ring_us'] + p['release_us'] > p['app_us']):
                errors.append(f'{idx}:probe_totals')
        if p[PEAK[0]] is not None:
            # One accepted drop requires a new 64 ms qualifying window.
            # One returned vote may straddle the beginning of the leg.
            if p['peak_accepted'] > ms // 64 + 1 or any(p[k] > 0xffffffff for k in PEAK):
                errors.append(f'{idx}:peak_votes')
        if p[WINDOW[0]] is not None:
            calls, elapsed, sleeps, timers, captures = (p[k] for k in WINDOW)
            # Captures can straddle a part boundary before the window closes.
            if (max(calls, elapsed, sleeps, timers, captures) > 0xffffffff or
                    not timers <= sleeps <= calls or (not calls and elapsed)):
                errors.append(f'{idx}:window')
        if p[SHADOW[0]] is not None:
            for group in SHADOW_GROUPS:
                calls, elapsed = (p[f'shadow_{group}_{k}'] for k in ('calls', 'us'))
                if max(calls, elapsed) > 0xffffffff or (not calls and elapsed):
                    errors.append(f'{idx}:shadow_{group}')
        if p['irq_sleeps'] is not None:
            sleeps, timers, longer = (p[k] for k in IRQ_STEP)
            if (not timers <= sleeps <= p['delay_calls'] or longer > sleeps or
                    (longer and (timers < 2 or longer > sleeps - 2))):
                errors.append(f'{idx}:irqstep_totals')
        if p['fixed_calls'] is not None:
            for group in APP_GROUPS:
                calls, blocks, timers, longer, ready, wall = (
                    p[f'{group}_{key}'] for key in APP_KEYS)
                if (p['extended'] is None or max(calls, blocks, timers, longer, ready, wall) > 0xffffffff
                        or not blocks >= calls >= ready or not blocks >= timers >= ready
                        or longer > blocks or (group == 'fixed' and longer)
                        or (longer and timers < 2) or (not calls and (blocks or wall))):
                    errors.append(f'{idx}:app_waits')
        if p['timed_out'] is not None and any(p[k] > 0xffffffff for k in WAITS):
            errors.append(f'{idx}:wait_range')
        if p['extended'] is not None and (sum(p[k] for k in POLL[:-1]) != p['timed_out'] or
                p['extended'] > sum(p[k] for k in WAITS) + 1 or
                p['long_retry'] + p['long_copy'] > p['extended'] + 1):
            errors.append(f'{idx}:poll_totals')
        if (p['ok'] != 1 or p['leg'] != leg or not 880 <= ms <= 1040 or
                not n >= p['over16'] >= p['long'] or not n <= p['frames'] <= n + 2 or
                not 0 < worst <= us <= n * worst or not .70 * ms * 1000 <= us <= 1.05 * ms * 1000 or
                (worst > 33333) != bool(p['long']) or (worst > 16667) != bool(p['over16']) or
                max(p['busy_us'], p['top_us']) > p['xo_us']):
            errors.append(f'{idx}:part_{leg}')
        p['fps'] = round(1e6 * n / us, 2) if us else None
    def remainder(key):
        return row[key] - sum(p[key] for p in parts)
    bridge = remainder('us')
    if (any(remainder(k) for k in ('ms', 'xo_us', 'busy_us', 'top_us')) or
            remainder('intervals') != int(vertical) or (bridge <= 0 if vertical else bridge != 0) or
            remainder('long') != int(bridge > 33333) or remainder('over16') != int(bridge > 16667) or
            max(bridge, *(p['max_us'] for p in parts)) != row['max_us']):
        errors.append(f'{idx}:part_totals')
    if vertical:
        row['turn_gap_us'] = bridge


def scan_summary(rows):
    if any('scan' not in r for r in rows):
        return None
    # Count scans over paired counter observations only. A 120 Hz scan
    # can repeat a buffer, and an in-place update may straddle a scan.
    out = {key: sum(r['scan'][key] for r in rows) for key in SCAN_FIELDS}
    pairs, span = out['pairs'], out['us']
    valid = bool(pairs and span and not out['failures'] and
                 all(abs(r['scan']['pairs'] - r['intervals']) <= 1 and
                     .95 * r['us'] <= r['scan']['us'] <= 1.05 * r['us'] for r in rows))
    if all('layout' in r for r in rows):
        counts = {k: sum(r['layout'][k] for r in rows) for k in LAYOUT_FIELDS}
        n = sum(counts.values())
        out['layout'] = dict(counts=counts, sampled=n,
            explicit_pct=round(100 * counts['full'] / n, 2) if n else None)
    if all('direct' in r for r in rows):
        direct = sum(r['direct'] for r in rows)
        out['outputs'] = dict(copied=out['layout']['sampled'], direct=direct)
        # Scan intervals cover ordinary copies only. A bypassed frame
        # breaks the series, even when both endpoint samples are valid.
        valid = valid and not direct
    if all('rotation' in r for r in rows):
        for group, names in [('rotation', ROTATION_FIELDS), ('jobs', JOB_FIELDS)]:
            out[group] = {key: sum(r[group][key] for r in rows) for key in names}
    if all('chain' in r for r in rows):
        out['chain'] = {g: {k: sum(r['chain'][g][k] for r in rows) for k in CHAIN_FIELDS}
                        for g in CHAIN_GROUPS}
    if all('stream' in r for r in rows):
        out['stream'] = {k: sum(r['stream'][k] for r in rows) for k in STREAM_FIELDS}
    if all('clock' in r for r in rows):
        out['clock'] = {k: sum(r['clock'][k] for r in rows) for k in CLOCK_FIELDS}
    if all('route' in r for r in rows):
        out['submit_path'] = {g: {k: sum(r['route'][g][k] for r in rows) for k in ROUTE_FIELDS}
                              for g in ROUTE_GROUPS}
    if all('supply' in r for r in rows):
        supply = {k: sum(r['supply'][k] for r in rows) for k in SUPPLY}
        covered = out['producer_gap_us'] - supply['unmatched_us']
        supply['coverage_pct'] = (round(100 * covered / out['producer_gap_us'], 2)
                                  if valid and out['producer_gap_us'] else None)
        out['supply'] = supply
        if all('retire' in r for r in rows):
            out['retire'] = {k: sum(r['retire'][k] for r in rows) for k in RETIRE}
            if all('cp' in r for r in rows):
                cp = {k: sum(r['cp'][k] for r in rows) for k in CP}
                pending = out['retire']['pending_us']
                observed = pending - cp['unseen_us']
                cp['coverage_pct'] = round(100 * observed / pending, 2) if valid and pending else None
                cp['after_pct'] = (round(100 * cp['after_observation_us'] / observed, 2)
                                   if valid and observed else None)
                out['cp'] = cp
    if all('stages' in r for r in rows):
        stages = {k: sum(r['stages'][k] for r in rows) for k in STAGES}
        stages['share_pct'] = {k: round(100 * stages[k] / stages['us'], 2)
                               if valid and stages['us'] else None for k in STAGES[2:7]}
        if all('admission' in r for r in rows):
            for group, keys, total in (('admission', ADMIT, 'admission_us'), ('upstream', UPSTREAM, 'supply_us')):
                values = {k: sum(r[group][k] for r in rows) for k in keys}
                values['share_pct'] = {k: round(100 * values[k] / stages[total], 2)
                                       if valid and stages[total] else None for k in keys}
                stages[group] = values
        out['slow_scan'] = stages
    # Deduplicate counter values within each contact. The first copy
    # opens a bucket and every positive delta opens exactly one more,
    # even if it spans several scans. In-place writes can tear or miss
    # a latch, so this measures occupied scan buckets, not visible FPS.
    out['copy_scan_buckets'] = None
    if valid and all(r.get('frames', 0) > 0 and r['ms'] > 0 and
                     r['scan']['pairs'] == r['frames'] - 1 and
                     r['scan']['same'] <= r['scan']['pairs'] and
                     ('layout' not in r or sum(r['layout'].values()) == r['frames'])
                     for r in rows):
        buckets = len(rows) + pairs - out['same']
        out['copy_scan_buckets'] = dict(count=buckets,
            per_second=round(1000 * buckets / sum(r['ms'] for r in rows), 2))
    out.update(valid=valid, interface_hz=round(1e6 * out['scans'] / span, 2) if valid else None,
               adjacent_pct=round(100 * out['adjacent'] / pairs, 2) if valid else None,
               multiple=pairs - out['same'] - out['adjacent'],
               producer_gap_pct=round(100 * out['producer_gap_us'] / span, 2) if valid else None)
    return out


def metrics(rows):
    intervals = sum(r['intervals'] for r in rows)
    us = sum(r['us'] for r in rows)
    wall = sum(r['ms'] for r in rows) * 1000
    measured = [r for r in rows if r['xo_us'] and max(r['busy_us'], r['top_us']) <= r['xo_us']]
    span = sum(r['xo_us'] for r in measured)
    # SWPART samples successful presentations (copies or confirmed flips) at
    # both ends. Retain the legacy interval FPS even for unsegmented logs.
    frames = sum(r['frames'] for r in rows) if all('frames' in r for r in rows) else None
    # Nested strict thresholds from ZornDragTiming26. Aggregate complete
    # contacts so the gap across a change of direction is counted once.
    bins = None
    long = sum(r['long'] for r in rows)
    if all('over8' in r and 'over16' in r for r in rows):
        over8 = sum(r['over8'] for r in rows)
        over16 = sum(r['over16'] for r in rows)
        bins = dict(le_8333_us=intervals - over8, us_8334_16667=over8 - over16,
                    us_16668_33333=over16 - long, gt_33333_us=long)
    parts = [p for r in rows for p in r.get('parts', [])]
    return dict(**gpu_window(rows, frames), peak_votes=peak_metrics(parts), surface_audit=surface_metrics(parts), runs=len(rows), wall_us=wall, frames=frames,
                app_waits=app_metrics(parts), handover=handover_metrics(parts),
                wall_fps=round(1e6 * frames / wall, 2) if frames is not None else None,
                interval_bins=bins,
                within_8333_pct=round(100 * bins['le_8333_us'] / intervals, 2) if bins and intervals else None,
                scan=scan_summary(rows), intervals=intervals, fps=round(1e6 * intervals / us, 2) if us else None,
                long_pct=round(100 * long / intervals, 2) if intervals else None,
                coverage_pct=round(100 * us / wall, 2) if wall else None,
                cpu_max_c=max(r['cpu_c'] for r in rows), gpu_max_c=max(r['gpu_c'] for r in rows),
                xo_runs=len(measured), busy_pct=round(100 * sum(r['busy_us'] for r in measured) / span, 2) if span else None,
                top_pct=round(100 * sum(r['top_us'] for r in measured) / span, 2) if span else None)


def summarize(text):
    rows, errors = [], []
    lock = None
    segmented = None
    for line in text.splitlines():
        if 'K80 SWLOCK ' in line:
            record = LOCK.search(line)
            if not record or lock is not None or not rows:
                errors.append('unexpected_lock')
                continue
            at, done, rc, sent, before, after, late, copies = map(int, record.groups())
            if (at < rows[-1]['start_ms'] + rows[-1]['ms'] or done != len(rows) - int(bool(rc)) or
                    any(not -1 <= value <= 64 for value in (before, after, late)) or copies < -1 or
                    (sent and (done != len(PLAN) or rc or before <= 0)) or
                    (not sent and (after, late, copies) != (-1, -1, -1))):
                errors.append('invalid_lock')
            lock = dict(at_ms=at, completed=done, status=rc, dispatched=bool(sent),
                        lit_points=[before, after, late], copies_5s=copies,
                        dark_and_idle=bool(sent and after == late == copies == 0))
            continue
        if lock is not None and ('K80 SWPART ' in line or 'K80 SWIPE ' in line):
            errors.append('gesture_after_lock')
        if 'K80 SWPART ' in line:
            match = PART.search(line)
            if not match or not rows or not segmented or int(match[1]) != rows[-1]['id'] or not rows[-1]['id']:
                errors.append('unexpected_part')
            else:
                values = (int(x) if x is not None else None for x in match.groups())
                rows[-1]['parts'].append(dict(zip(PART_FIELDS, values)))
            continue
        if 'K80 SWIPE ' not in line:
            continue
        stream = STREAM.search(line)
        if stream:
            line = line[:stream.start()]
        clock = CLOCK.search(line)
        if stream and not clock:
            errors.append('stream_without_clock')
        if clock:
            line = line[:clock.start()]
        route = ROUTE.search(line)
        if clock and not route:
            errors.append('clock_without_route')
        if route:
            line = line[:route.start()]
        chain = CHAIN.search(line)
        if route and not chain:
            errors.append('route_without_chain')
        if chain:
            line = line[:chain.start()]
        direct = DIRECT.search(line)
        if chain and not direct:
            errors.append('chain_without_direct')
        if direct:
            line = line[:direct.start()]
        rotation = ROTATION.search(line)
        if direct and not rotation:
            errors.append('direct_without_rotation')
        if rotation:
            line = line[:rotation.start()]
        layout = LAYOUT.search(line)
        if layout:
            line = line[:layout.start()]
        if rotation and not layout:
            errors.append('rotation_without_layout')
        scan = SCAN.search(line)
        if layout and not scan:
            errors.append('layout_without_scan')
        match = ROW.search(line[:scan.start()] if scan else line)
        if not match:
            errors.append('malformed')
            continue
        (idx, p, rc, start, ms, sent, late, raw, lift, cpu, gpu, span, busy, top,
         n, us, tail, slow, worst, over16, over33, lost) = [
            int(x, 16 if i in (7, 8) else 10) for i, x in enumerate(match.groups()[:-1])]
        count = match.groups()[-1]
        if segmented is None:
            segmented = count is not None
        if segmented != (count is not None) or (count is not None and
                int(count) != (0 if rc or not idx else 1 if p <= 2 else 2)):
            errors.append(f'{idx}:part_count')
        if idx != len(rows) or idx >= len(PLAN) or p != PLAN[idx]:
            errors.append(f'order:{idx}')
            continue
        status = STATUS[rc] if rc < len(STATUS) else 'unknown'
        if rc or raw or lift:
            errors.append(f'{idx}:{status}' if rc else f'{idx}:dispatch')
        else:
            steps = (60, 120, 120, 240, 240)[p]
            if sent != steps + 1 or late > 40 or not 8 * steps <= ms <= 8 * steps + 80:
                errors.append(f'{idx}:timing')
            if not start or (rows and start < rows[-1]['start_ms'] + rows[-1]['ms']):
                errors.append(f'{idx}:time_order')
            if (lost or n > 1024 or tail != (n + 99) // 100 or not n >= over16 >= over33 or
                    not us >= slow >= worst or slow > tail * worst or us > n * worst or us < n):
                errors.append(f'{idx}:samples')
            if idx and (not n or not .70 * ms * 1000 <= us <= 1.05 * ms * 1000):
                errors.append(f'{idx}:coverage')
        rows.append(dict(id=idx, phase=PHASE[p], status=status, start_ms=start, ms=ms, reports=sent,
                         late_ms=late, raw=raw, lift=lift, cpu_c=cpu / 10, gpu_c=gpu / 10,
                         xo_us=span, busy_us=busy, top_us=top, intervals=n, us=us, long=over33,
                         max_us=worst, lost=lost, fps=round(1e6 * n / us, 2) if us else None))
        if segmented:
            rows[-1].update(parts=[], over16=over16)
        if scan:
            stats = dict(zip(SCAN_FIELDS, map(int, scan.groups()[1:8])))
            if scan[9] is not None:
                supply = dict(zip(SUPPLY, map(int, scan.groups()[8:13])))
                covered = stats['producer_gap_us'] - supply['unmatched_us']
                if (supply['matched'] > stats['pairs'] or
                        sum(supply[k] for k in SUPPLY[1:4]) != covered or
                        bool(covered) != bool(supply['matched']) or covered < supply['matched']):
                    errors.append(f'{idx}:supply')
                rows[-1]['supply'] = supply
                if scan[14] is not None:
                    retire = dict(zip(RETIRE, map(int, scan.groups()[13:16])))
                    if sum(retire.values()) != supply['between_us']:
                        errors.append(f'{idx}:retire')
                    rows[-1]['retire'] = retire
                    if scan[17] is not None:
                        cp = dict(zip(CP, map(int, scan.groups()[16:19])))
                        if sum(cp.values()) != retire['pending_us']:
                            errors.append(f'{idx}:cp')
                        rows[-1]['cp'] = cp
                        if scan[20] is not None:
                            stages = dict(zip(STAGES, map(int, scan.groups()[19:28])))
                            hits, duration = stages['pairs'], stages['us']
                            missing = stages['missing_pairs']
                            short = stats['pairs'] - hits - missing
                            residual = stats['us'] - duration
                            if (short < 0 or duration < 33334 * hits or
                                    residual < short + 33334 * missing or
                                    (not missing and residual > 33333 * short) or
                                    bool(duration) != bool(hits) or
                                    sum(stages[k] for k in STAGES[2:7]) != duration or
                                    stages['supply_us'] > stats['producer_gap_us'] or
                                    stages['clear_overlap_us'] > stages['head_us']):
                                errors.append(f'{idx}:stages')
                            rows[-1]['stages'] = stages
                            if scan[29] is not None:
                                admit = dict(zip(ADMIT, map(int, scan.groups()[28:34])))
                                upstream = dict(zip(UPSTREAM, map(int, scan.groups()[34:])))
                                if (sum(admit.values()) != stages['admission_us'] or
                                        sum(upstream.values()) != stages['supply_us']):
                                    errors.append(f'{idx}:path')
                                rows[-1].update(admission=admit, upstream=upstream)
            if layout:
                bins = dict(zip(LAYOUT_FIELDS, map(int, layout.groups())))
                samples = sum(bins.values())
                if samples > 0xffffffff or (idx and not stats['failures'] and
                        abs(samples - stats['pairs'] - 1) > 1):
                    errors.append(f'{idx}:layout')
                rows[-1]['layout'] = bins
                if direct:
                    rows[-1]['direct'] = int(direct[1])
                    if int(direct[1]) > 0xffffffff:
                        errors.append(f'{idx}:direct')
                if rotation:
                    values = list(map(int, rotation.groups()))
                    unpaired, same, other, batch, a, b, ga, gb = values[8:]
                    if (max(values) > 0xffffffff or sum(values[:6]) != samples or
                            max(values[6:8]) > samples or batch > unpaired + same + other or
                            a > same or b > other or (not a and ga) or (not b and gb) or
                            ga + gb > 2100000):
                        errors.append(f'{idx}:rotation_or_jobs')
                    rows[-1].update(rotation=dict(zip(ROTATION_FIELDS, values[:8])),
                                    jobs=dict(zip(JOB_FIELDS, values[8:])))
                    if chain:
                        it = iter(map(int, chain.groups()))
                        groups = {g: {k: next(it) for k in CHAIN_FIELDS} for g in CHAIN_GROUPS}
                        for group in groups.values():
                            count, thread, gap, waits, worker, to_wait, after = group.values()
                            if (max(group.values()) > 0xffffffff or thread > count or
                                    not worker <= waits <= count or to_wait + after > gap or
                                    (not waits and to_wait + after) or (not count and gap) or
                                    (waits == count and to_wait + after != gap)):
                                errors.append(f'{idx}:chain')
                        if (sum(g['pairs'] for g in groups.values()) != a or
                                sum(g['gap_us'] for g in groups.values()) != ga):
                            errors.append(f'{idx}:chain_coverage')
                        rows[-1]['chain'] = groups
                        if route:
                            it = iter(map(int, route.groups()))
                            paths = {g: {k: next(it) for k in ROUTE_FIELDS} for g in ROUTE_GROUPS}
                            to_cp = 0
                            for name, path in paths.items():
                                expected, span = ((b, gb) if name == 'different' else
                                    (groups[name]['wait_ok'], groups[name]['after_wait_us']))
                                matched, early, before, pre, serial, context, issue, unknown, cp, stored, after = path.values()
                                if (max(path.values()) > 0xffffffff or not early <= matched <= expected or
                                        stored > matched or after > before or (not stored and after) or
                                        (matched == early and before) or (not matched and pre + serial + context + issue) or
                                        (matched == expected and unknown) or (not expected and cp) or
                                        before + pre + serial + context + issue + unknown != span):
                                    errors.append(f'{idx}:submit_path_{name}')
                                to_cp += cp
                            if to_cp + ga + gb > 2100000:
                                errors.append(f'{idx}:submit_path_span')
                            rows[-1]['route'] = paths
                            if clock:
                                timing = dict(zip(CLOCK_FIELDS, map(int, clock.groups())))
                                cap, other = paths['captured'], paths['different']
                                between, silent = timing['between'], timing['no_notify']
                                before, after = timing['before_notify_us'], timing['after_notify_us']
                                quiet, samples = timing['no_notify_us'], timing['gate_samples']
                                total = sum(timing[k] for k in CLOCK_FIELDS[10:])
                                if (max(timing.values()) > 0xffffffff or
                                        between + silent != cap['stored_before_entry'] or
                                        before + after + quiet != cap['after_store_us'] or
                                        before < between or (not between and before + after) or
                                        (not silent and quiet) or samples > other['matched'] or
                                        (not samples and total) or total > other['context_us'] or
                                        (samples == other['matched'] and total != other['context_us'])):
                                    errors.append(f'{idx}:frame_clock')
                                rows[-1]['clock'] = timing
                                if stream:
                                    audit = dict(zip(STREAM_FIELDS, map(int, stream.groups())))
                                    covered, calls, legacy, peers, skipped = list(audit.values())[:5]
                                    lost = audit['unknown']
                                    restore = audit['restore_routes_us'] + audit['other_restore_us']
                                    select = sum(audit[k] for k in STREAM_FIELDS[6:10]) + audit['other_select_us']
                                    if (max(audit.values()) > 0xffffffff or covered + lost != samples or
                                            not 6*covered <= calls <= 8*covered or calls % 2 or legacy > calls or
                                            peers > calls*255 or skipped > min(peers, legacy*255) or
                                            (not covered and restore + select) or
                                            (calls == 6*covered and audit['restore_routes_us']) or
                                            restore > timing['restore_us'] or select > timing['select_us'] or
                                            (not lost and (restore != timing['restore_us'] or select != timing['select_us']))):
                                        errors.append(f'{idx}:stream_scan')
                                    rows[-1]['stream'] = audit
            rows[-1].update(over8=int(scan[1]), scan=stats)
            if (not segmented or not over16 <= int(scan[1]) <= n or
                    stats['same'] + stats['adjacent'] > stats['pairs'] or
                    stats['producer_gap_us'] > stats['us'] or
                    stats['scans'] < stats['adjacent'] + 2 * (stats['pairs'] - stats['same'] - stats['adjacent'])):
                errors.append(f'{idx}:scan')
    if len({'stream' in r for r in rows}) > 1:
        errors.append('mixed_stream')
    if len({'clock' in r for r in rows}) > 1:
        errors.append('mixed_clock')
    if len({'route' in r for r in rows}) > 1:
        errors.append('mixed_route')
    if len({'chain' in r for r in rows}) > 1:
        errors.append('mixed_chain')
    if len({'direct' in r for r in rows}) > 1:
        errors.append('mixed_direct')
    if len({'rotation' in r for r in rows}) > 1:
        errors.append('mixed_rotation')
    if len({'layout' in r for r in rows}) > 1:
        errors.append('mixed_layout')
    if len({'supply' in r for r in rows}) > 1:
        errors.append('mixed_supply')
    if len({'retire' in r for r in rows}) > 1:
        errors.append('mixed_retire')
    if len({'admission' in r for r in rows}) > 1:
        errors.append('mixed_path')
    if len({'stages' in r for r in rows}) > 1:
        errors.append('mixed_stages')
    if len({'cp' in r for r in rows}) > 1:
        errors.append('mixed_cp')
    if len({'scan' in r for r in rows}) > 1:
        errors.append('mixed_scan')
    if segmented:
        if len({p[SURFACE_FIELDS[0]] is None for r in rows for p in r['parts']}) > 1:
            errors.append('mixed_surface_audit')
        if len({p[DPU_FIELDS[0]] is None for r in rows for p in r['parts']}) > 1:
            errors.append('mixed_dpu_probe')
        if len({p[SCOPE_FIELDS[0]] is None for r in rows for p in r['parts']}) > 1:
            errors.append('mixed_scope')
        if len({p[PEAK[0]] is None for r in rows for p in r['parts']}) > 1:
            errors.append('mixed_peak')
        if len({p[WINDOW[0]] is None for r in rows for p in r['parts']}) > 1:
            errors.append('mixed_window')
        if len({p[SHADOW[0]] is None for r in rows for p in r['parts']}) > 1:
            errors.append('mixed_shadow')
        if len({p['irq_sleeps'] is None for r in rows for p in r['parts']}) > 1:
            errors.append('mixed_irqstep')
        if len({p['selected_calls'] is None for r in rows for p in r['parts']}) > 1:
            errors.append('mixed_probe')
        if len({p['ring_calls'] is None for r in rows for p in r['parts']}) > 1:
            errors.append('mixed_owner')
        if len({p['app_us'] is None for r in rows for p in r['parts']}) > 1:
            errors.append('mixed_drain')
        if len({p['hint_calls'] is None for r in rows for p in r['parts']}) > 1:
            errors.append('mixed_handover')
        if len({p['fixed_calls'] is None for r in rows for p in r['parts']}) > 1:
            errors.append('mixed_app_waits')
        if len({p['extended'] is None for r in rows for p in r['parts']}) > 1:
            errors.append('mixed_poll')
        if len({p['timed_out'] is None for r in rows for p in r['parts']}) > 1:
            errors.append('mixed_progress_waits')
        if len({p['frame_votes'] is None for r in rows for p in r['parts']}) > 1:
            errors.append('mixed_frame_votes')
        for row in rows[1:]:
            check_parts(row, errors)
            row['frames'] = sum(p['frames'] for p in row['parts'])
            if 'direct' in row:
                if abs(sum(row['layout'].values()) + row['direct'] - row['frames']) > 1:
                    errors.append(f"{row['id']}:output_count")
                for part in row['parts']:
                    part['mixed_output'] = bool(row['direct'])
            row['wall_fps'] = round(1000 * row['frames'] / row['ms'], 2) if row['ms'] else None
    if len(rows) != len(PLAN):
        errors.append('incomplete')
    groups = {} if errors else {p: metrics([r for r in rows if r['phase'] == p]) for p in PHASE[1:]}
    # Pool intervals over measured time. The home swipe only prepares the UI.
    result = dict(valid=not errors, errors=errors, by_phase=groups, rows=rows, lock=lock,
                  scored=metrics(rows[1:]) if not errors else None,
                  by_round=[metrics(rows[i:i + 4]) for i in range(1, len(PLAN), 4)] if not errors else [])
    if segmented:
        by_name = {}
        if not errors:
            for row in rows:
                for part in row['parts']:
                    by_name.setdefault(part['name'], []).append(part)
        result['by_part'] = {name: part_metrics(parts) for name, parts in by_name.items()}
    return result


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('logs', nargs='+', type=Path)
    parser.add_argument('--require-dark-idle', action='store_true',
                        help='also require one Power tap, two dark grid samples and no copies between them')
    args = parser.parse_args()
    reports = {str(p): summarize(p.read_text(errors='replace')) for p in args.logs}
    print(json.dumps(reports, indent=2))
    if not all(v['valid'] for v in reports.values()):
        raise SystemExit(1)
    if args.require_dark_idle and not all(v['lock'] and v['lock']['dark_and_idle'] for v in reports.values()):
        raise SystemExit(2)
