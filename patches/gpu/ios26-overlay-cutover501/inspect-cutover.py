#!/usr/bin/env python3
"""Bind the first clean manual frame to the still-active DSI session."""
import re

FIELD = re.compile(rb',ov501=([0-9a-f]{1,8}(?:/[0-9a-f]{1,8}){2})(?=,|\r\n)')
CLEAN_TAIL_US = 12_000_000


def inspect(raw, tag):
    if len(raw) > 119808 or not re.fullmatch('[0-9a-f]{32}', tag):
        raise ValueError('Invalid overlay cutoff archive')
    prefix = b'K80 GPU PROGRESS ' + tag.encode() + b' seq='
    rows, record, copies = raw.splitlines(keepends=True), None, 0
    for index, row in enumerate(rows):
        if b',ov501=' not in row:
            continue
        match = FIELD.search(row)
        if (not match or row.count(b',ov501=') != 1 or not row.startswith(prefix)
                or not row.endswith(b'\r\n') or len(row) > 3072):
            raise ValueError('Invalid overlay cutoff progress row')
        current = tuple(int(word, 16) for word in match[1].split(b'/'))
        if record is not None and current != record:
            raise ValueError('Published overlay cutoff changed')
        record = current
        rows[index] = row[:match.start()] + row[match.end():]
        copies += 1
    if record is None:
        return None, raw
    target, first, marked = record
    if not 0 < target <= first < 300_000_000 or marked >= 2048:
        raise ValueError('Overlay cutoff time or count is invalid')
    return dict(target_us=target, first_clean_completion_us=first,
                marked_completions=marked, copies=copies), b''.join(rows)


def bind(cutover, session, hardware):
    if not cutover or not hardware or session['result'] != 'restored':
        raise ValueError('Missing confirmed manual or restored stage')
    target, first, marked = (cutover[key] for key in
                            ('target_us', 'first_clean_completion_us', 'marked_completions'))
    expected = session['start_us'] + session['nominal_duration_us'] - CLEAN_TAIL_US
    if not (abs(target - expected) <= 1
            and session['first_DSI_completion_us'] <= first <= session['last_DSI_completion_us']
            and first <= session['stop_us'] < hardware['start_us']
            and marked < session['completed']):
        raise ValueError('The clean DSI completion is outside the scheduled trial')
    clean = session['completed'] - marked
    return dict(cutover, clean_completions=clean,
                nominal_clean_tail_us=session['stop_us'] - target,
                cutoff_to_first_clean_us=first - target,
                observed_clean_span_us=session['last_DSI_completion_us'] - first,
                post_refresh_sample_start_us=hardware['start_us'])
