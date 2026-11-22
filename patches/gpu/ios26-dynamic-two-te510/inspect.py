#!/usr/bin/env python3
"""Read confirmed compositor transfers during the 2-TE portion of one boot."""
import re

PREFIX = b'K80 GPU PROGRESS '
FIELD = re.compile(rb',tl510=([0-9a-f]{1,8}(?:/[0-9a-f]{1,8}){7})(?=,|\r\n)')
APPLIED = 6


def inspect(raw, tag):
    if len(raw) > 119808 or not re.fullmatch('[0-9a-f]{32}', tag):
        raise ValueError('Invalid 2-TE archive or boot identity')
    prefix = PREFIX + tag.encode('ascii') + b' seq='
    rows, values, copies = raw.splitlines(keepends=True), None, 0
    for index, row in enumerate(rows):
        if not row.startswith(PREFIX):
            break
        if b',tl510=' not in row:
            continue
        match = FIELD.search(row)
        if (not match or not row.startswith(prefix) or row.count(b',tl510=') != 1
                or not row.endswith(b'\r\n') or len(row) > 3072):
            raise ValueError('Invalid 2-TE progress row')
        current = [int(word, 16) for word in match[1].split(b'/')]
        if values is not None and values != current:
            raise ValueError('Published 2-TE result changed')
        values = current
        copies += 1
        rows[index] = row[:match.start()] + row[match.end():]
    if values is None:
        return None, raw
    entry, exit_, arm, attempts, completed, refused, first, last = values
    if (not 0 <= entry <= APPLIED or not 0 <= exit_ <= APPLIED or arm > 65535
            or not 0 <= attempts <= 1535 or attempts - completed - refused not in (0, 1)
            or (entry != APPLIED and (exit_ or arm or attempts))
            or (not arm and attempts) or (not completed and (first or last))
            or (completed and not 0 < first <= last < 300_000_000)
            or (completed == 1 and first != last) or (completed > 1 and first == last)):
        raise ValueError('Invalid 2-TE transaction result')
    return dict(entry_phase=entry, exit_phase=exit_, arm_lines=arm, attempts=attempts,
                completed=completed, refused=refused, first_us=first or None, last_us=last or None,
                copies=copies, physical_screen_fps_measured=False), b''.join(rows)


def bind(report, session):
    if report is None:
        return None
    if (not session or session['completed'] < 1 or report['attempts'] >= session['attempts']
            or report['completed'] >= session['completed'] or report['refused'] > session['refused']
            or (report['completed'] and not session['first_DSI_completion_us'] < report['first_us']
                <= report['last_us'] == session['last_DSI_completion_us'])
            or (session['result'] == 'restored' and report['entry_phase'] == APPLIED
                and report['exit_phase'] != APPLIED)
            or (session['result'] != 'transfer_uncertain' and
                report['attempts'] != report['completed'] + report['refused'])):
        raise ValueError('2-TE cadence record does not match the owning scanout session')
    return report
