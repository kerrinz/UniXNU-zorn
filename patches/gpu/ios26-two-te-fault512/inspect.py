#!/usr/bin/env python3
"""Read the retained DSI transaction fault from the matching serial boot."""
import re

FIELD = re.compile(rb',tf512=([0-9a-f]{1,8}(?:/[0-9a-f]{1,8}){9})(?=,|\r\n)')
REASONS = ('unclassified', 'sample_failed', 'unexpected_flush', 'clock_regressed', 'poll_gap',
           'done_without_latched_kickoff', 'autorefresh_status_unreadable', 'autorefresh_busy',
           'frame_counter_unreadable', 'clock_lease_lost', 'completion_ack_failed',
           'frame_delta_mismatch', 'source_unreadable', 'source_mismatch', 'first_source_write',
           'second_source_write', 'flush_write', 'program_sample_failed', 'flush_not_pending',
           'events_already_active', 'write_line_advanced')


def inspect(raw, tag):
    if len(raw) > 119808 or not re.fullmatch('[0-9a-f]{32}', tag):
        raise ValueError('Invalid 2-TE fault archive or boot identity')
    progress = b'K80 GPU PROGRESS '
    prefix = progress + tag.encode('ascii') + b' seq='
    rows, values, copies = raw.splitlines(keepends=True), None, 0
    for index, row in enumerate(rows):
        if not row.startswith(progress):
            break
        if b',tf512=' not in row:
            continue
        match = FIELD.search(row)
        if (not match or not row.startswith(prefix) or row.count(b',tf512=') != 1
                or not row.endswith(b'\r\n') or len(row) > 3072):
            raise ValueError('Invalid 2-TE fault progress row')
        words = [int(word, 16) for word in match[1].split(b'/')]
        if values is not None and values != words:
            raise ValueError('Published 2-TE fault changed')
        values = words
        rows[index] = row[:match.start()] + row[match.end():]
        copies += 1
    if values is None:
        return None, raw
    seq, status, reason, flags, dsi, tear, line, delta, gap, polls = values
    if (not 2 <= seq <= 1536 or status not in (9, 10, 11, 12) or reason >= len(REASONS)
            or flags > 3 or polls > 100):
        raise ValueError('Invalid retired transaction evidence')
    return dict(sequence=seq, status=status, failure_code=reason, failure=REASONS[reason],
                phase_flags=flags, last_dsi=dsi, last_tear=tear, last_write_line=line, frame_delta=delta,
                max_poll_gap_us=gap, polls=polls, copies=copies), b''.join(rows)


def bind(fault, dynamic, session):
    if fault is None:
        return None
    if (not dynamic or not session or session['result'] != 'transfer_uncertain'
            or not session['retain'] or fault['sequence'] != session['attempts']
            or fault['status'] != session['last_transfer']
            or dynamic['attempts'] != dynamic['completed'] + dynamic['refused'] + 1):
        raise ValueError('The 2-TE fault does not match the retained scanout session')
    return fault
