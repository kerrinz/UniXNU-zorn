#!/usr/bin/env python3
"""Validate manual ordinary flips across the diagnostic boundary."""
import base64
import re

DURATION = 96_000_000
TAIL_MAX = 24_000_000
MAX_ATTEMPTS = 3072
BOOT_CUTOFF = 245_000_000
MARKER_LAST = 2047
RECORDS = dict(ls521=10, tl521=8, tf521=10, ov521=3, au521=7, rgb453=5)
# The original wire encodes optional display breakdowns beside the owner records.
# Their captured bytes remain in cdc.raw and are not needed to prove ownership.
OPTIONAL = {'st408', 'lo431', 'tm462', 'pg470', 'lg483', 'dl493', 'db498', 'te499'}


def checked(ok, message):
    if not ok:
        raise ValueError(message)


def inspect(wire, tag):
    checked(len(wire) <= 119808 and re.fullmatch('[0-9a-f]{32}', tag), 'Invalid trial wire or tag')
    fields = {name.encode() for name in (*RECORDS, *OPTIONAL, 'pc523')}
    prefix = b'K80 GPU PROGRESS ' + tag.encode() + b' seq='
    current, copies = {}, {}
    lines = wire.split(b'\r\n')
    for seq, row in enumerate(lines):
        if not row.startswith(b'K80 GPU PROGRESS '):
            break
        checked(seq < 30 and len(row) <= 3070 and row.startswith(prefix + str(seq).encode() + b','),
                'Invalid same-boot progress frame')
        keep, seen = [], set()
        for item in row.split(b','):
            name, _, value = item.partition(b'=')
            if name not in fields:
                keep.append(item)
                continue
            label = name.decode()
            checked(name not in seen, 'Repeated progress record')
            seen.add(name)
            if label in OPTIONAL:
                continue
            if label in RECORDS:
                number = RECORDS[label]
                checked(re.fullmatch(rb'[a-f0-9]{1,8}(?:/[a-f0-9]{1,8}){' + str(number - 1).encode() + rb'}', value),
                        f'Invalid {label} wire syntax')
                value = tuple(int(part, 16) for part in value.split(b'/'))
            else:
                decoded = base64.b64decode(value, validate=True)
                checked(len(decoded) == 2 * ((DURATION + TAIL_MAX) // 1_000_000 + 1) and base64.b64encode(decoded) == value,
                        'Invalid per-second cadence')
                value = list(zip(decoded[::2], decoded[1::2], strict=True))
            checked(label not in current or current[label] == value, f'{label} changed after publication')
            current[label] = value
            copies[label] = copies.get(label, 0) + 1
        lines[seq] = b','.join(keep)
    return bind(current, copies), b'\r\n'.join(lines)


def bind(records, copies):
    if 'ls521' not in records:
        checked(not records, 'Display records exist without the long owner result')
        return None

    start, stop, first, last, attempts, completed, refused, transfer, status, retain = records['ls521']
    states = {9: 'transfer_uncertain', 10: 'restore_uncertain', 11: 'restored'}
    checked(status in states and retain == (status != 11), 'Unexpected ownership state')
    checked(0 < start <= stop < BOOT_CUTOFF and stop - start <= DURATION + TAIL_MAX + 200_000, 'Window exceeded its bound')
    checked(0 <= completed + refused <= attempts <= MAX_ATTEMPTS and
            attempts - completed - refused in ((0, 1) if status == 9 else (0,)) and 0 <= transfer <= 13,
            'Inconsistent attempt totals')
    checked((0 < start < first <= last <= stop) if completed else first == last == 0,
            'Completion times are outside the owner window')
    if status == 11:
        checked(attempts == MAX_ATTEMPTS or stop - start >= 65_000_000 - 200_000, 'Session shorter than minimum manual budget')

    session = dict(start_us=start, stop_us=stop, nominal_duration_us=DURATION,
                   first_DSI_completion_us=first or None, last_DSI_completion_us=last or None,
                   attempts=attempts, completed=completed, refused=refused, last_transfer=transfer,
                   result=states[status], retain=bool(retain), attempt_limit_reached=attempts == MAX_ATTEMPTS)
    dynamic = None
    if 'tl521' in records:
        entry, exit_, window, da, dc, dr, df, dl = records['tl521']
        checked(0 <= entry <= 6 and 0 <= exit_ <= 6 and window <= 65535 and da < attempts and
                dc < completed and dr <= refused and 0 <= da - dc - dr <= (status == 9) and
                (not da or entry == 6 and window) and
                ((first < df <= dl == last) if dc else df == dl == 0) and
                (status != 11 or entry != 6 or exit_ == 6), 'Invalid dynamic 2-TE result')
        dynamic = dict(entry_phase=entry, exit_phase=exit_, arm_lines=window, attempts=da,
                       completed=dc, refused=dr, first_us=df, last_us=dl, copies=copies['tl521'])
    fault = records.get('tf521')
    if fault:
        checked(dynamic and status == 9 and fault[0] == attempts and fault[1] == transfer and
                fault[1] in (9, 10, 11, 12) and fault[2] <= 20 and fault[3] <= 3 and fault[-1] <= 100,
                'Fault differs from its retained transfer')
    overlay = None
    if 'ov521' in records:
        target, clean, marked = records['ov521']
        checked(status == 11 and start <= target <= start + 60_000_000 and
                first <= clean <= last and target <= clean and marked <= MARKER_LAST and marked < completed and
                (target == start + 60_000_000 or marked == MARKER_LAST), 'Invalid overlay cutoff')
        overlay = dict(target_us=target, first_clean_completion_us=clean, marked_completions=marked,
                       clean_completions=completed-marked, clean_span_us=last-clean, copies=copies['ov521'])
    restored = None
    if 'au521' in records:
        duration, config, begin, end, intf, mdp, te = records['au521']
        checked(status == 11 and duration == DURATION and config == 0x8000003C and
                stop <= begin < end < BOOT_CUTOFF and 990_000 <= end-begin <= 1_500_000,
                'Post-handoff counter window differs')
        restored = dict(config=config, start_us=begin, stop_us=end, interface_delta=intf,
                        mdp_delta=mdp, tear_read_delta=te, copies=copies['au521'])
    bins = records.get('pc523')
    if bins is not None:
        checked('rgb453' in records and sum(x for x, _ in bins) == completed and all(y <= x for x, y in bins)
                and sum(y for _, y in bins) == records['rgb453'][2], 'Per-second cadence differs from owner totals')
        boundary = DURATION // 1_000_000
        session['tail_completed'] = sum(x for x, _ in bins[boundary:])
        session['tail_changed'] = sum(y for _, y in bins[boundary:])
        checked(all(x == 0 for x, _ in bins[(stop-start)//1_000_000+1:]),
                'Cadence extends beyond the last active second')
    return dict(sustained=session, dynamic=dynamic, fault_words=fault, overlay=overlay,
                restored=restored, cadence_bins=bins, report_copies=copies)
