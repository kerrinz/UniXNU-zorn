#!/usr/bin/env python3
"""Read the display timing embedded in the initial K80 CDC progress frames."""
import argparse
import base64
import hashlib
import json
from pathlib import Path
import re
import struct

from inspect_ios26_scanout_timing import scanout_prefix


LINE_START = b'K80 GPU PROGRESS '
FIELD = b',ds381='
LINE_LIMIT = 3072
PROGRESS_LIMIT = 30
MAX_FLIPS = 32
MAX_WINDOW_US = 500_000
STATE = {
    1: 'route_unavailable', 2: 'publication_closed', 3: 'producer_deadline',
    4: 'writer_unavailable', 5: 'mapping_unavailable', 6: 'entry_refused',
    7: 'entry_uncertain', 9: 'transfer_uncertain', 10: 'restore_uncertain', 11: 'restored',
}
HEADER = struct.Struct('<16I')
MAX_TOKEN_BYTES = 4 * ((HEADER.size + MAX_FLIPS * 4 + 2) // 3)


def decode(token, expected_te):
    if not token or len(token) > MAX_TOKEN_BYTES:
        raise ValueError('Early DSI token length differs')
    raw = base64.b64decode(token, validate=True)
    if len(raw) < HEADER.size or base64.b64encode(raw) != token:
        raise ValueError('Early DSI binary format differs')
    (te, status, retain, start, stop, attempts, completed, refused, capped, changed,
     enter, restore, config, waits, idle, maximum) = HEADER.unpack_from(raw)
    full_window = status >= 9
    if (te != expected_te or status not in STATE or retain != int(status in (7, 9, 10))
            or not completed <= attempts <= MAX_FLIPS
            or attempts != completed + refused + int(status == 9)
            or capped not in (0, 1) or (capped and attempts != MAX_FLIPS)
            or changed >> completed or len(raw) != HEADER.size + 4 * completed
            or not idle <= waits <= attempts or (not waits and maximum) or (idle and not maximum)
            or (not full_window and any((start, stop, attempts, capped)))
            or (status <= 6 and enter) or (status == 7 and not 1 <= enter <= 5)
            or (full_window and (enter != 6 or not 0 < start < stop < 300_000_000
                                or abs(stop - start - MAX_WINDOW_US) > 2))
            or (status <= 9 and (restore or config))
            or (status == 10 and (restore > 6 or config != (0x8000003c if restore == 6 else 0)))
            or (status == 11 and (restore != 6 or config != 0x8000003c))):
        raise ValueError('Early DSI timing counters differ')

    times = struct.unpack_from(f'<{completed}I', raw, HEADER.size)
    if any(a >= b for a, b in zip((0, *times), times)) or (times and start + times[-1] > stop + 100_000):
        raise ValueError('Early DSI completion timestamps differ')
    return dict(cadence_TE=te, result=STATE[status], retain=bool(retain), start_us=start, stop_us=stop,
                attempts=attempts, completed=completed, refused=refused, cap_reached=bool(capped),
                entry_phase=enter, restore_phase=restore, final_config=config, sampled_RGB_grid_points=64,
                prior_DSI_idle_wait=dict(attempts=waits, reached_idle=idle, max_elapsed_us=maximum),
                frames=[dict(completed_us=start + offset, sampled_RGB_changed=bool(changed & (1 << i)))
                        for i, offset in enumerate(times)])


def inspect(data, boot_tag, expected_te, *, full=None):
    if not re.fullmatch('[0-9a-f]{32}', boot_tag) or expected_te not in (0, 1, 2):
        raise ValueError('Expected boot identity or cadence differs')
    prefix = LINE_START + boot_tag.encode('ascii') + b' seq='
    at, sequence, copies = 0, 0, 0
    expected = None
    # Stop at the first non-progress envelope. The retained CDC producer sends
    # the full binary observer, screenshot and panic packets after these lines.
    while data.startswith(LINE_START, at):
        if not data.startswith(prefix, at) or sequence == PROGRESS_LIMIT:
            raise ValueError('Early DSI progress identity or frame budget differs')
        limit = at + LINE_LIMIT
        end = data.find(b'\r\n', at, limit)
        if end < 0:
            if len(data) > limit:
                raise ValueError('Early DSI progress line exceeds source limit')
            break  # A partial line supplies no observation.
        if end + 2 > limit:
            raise ValueError('Early DSI progress line exceeds source limit')
        seq_field = str(sequence).encode('ascii') + b','
        if not data.startswith(seq_field, at + len(prefix)):
            raise ValueError('Early DSI progress sequence differs')
        line = data[at:end]
        if FIELD in line:
            if sequence < 3 or line.count(FIELD) != 1:
                raise ValueError('Early DSI timing publication or duplicate field differs')
            token = line.partition(FIELD)[2].split(b',', 1)[0]
            if expected is None:
                expected = token
            elif token != expected:
                raise ValueError('Early DSI timing changed after publication')
            copies += 1
        at = end + 2
        sequence += 1

    report = dict(boot_tag=boot_tag, expected_cadence_TE=expected_te, progress_frames=sequence,
                  copies_received=copies, early_DSI=None, fixed_250ms=None,
                  full_scanout_cross_checked=False, unique_complete_panel_frames_per_second=None)
    if expected is None:
        return report
    summary = decode(expected, expected_te)
    report['early_DSI'] = summary
    # Only the completion and sampled-pixel fields are available in the early
    # packet. Leave queue/transfer phase metrics to the full observer.
    if summary['start_us']:
        within = [frame for frame in summary['frames'] if frame['completed_us'] <= summary['stop_us']]
        report['fixed_250ms'] = scanout_prefix(summary, 250_000, within)
    if full is not None:
        observed = full.get('live_scanout')
        fields = ('result', 'retain', 'start_us', 'stop_us', 'attempts', 'completed', 'refused',
                  'cap_reached', 'entry_phase', 'restore_phase', 'final_config')
        if (full.get('boot_tag') != boot_tag or not observed
                or any(observed.get(key) != summary[key] for key in fields)
                or observed.get('sampled_RGB_grid_points') != summary['sampled_RGB_grid_points']
                or observed.get('writer_gate', {}).get('prior_DSI_idle_wait') != summary['prior_DSI_idle_wait']
                or len(observed['frames']) != summary['completed']
                or any(any(row.get(key) != value for key, value in early.items())
                       for row, early in zip(observed['frames'], summary['frames']))):
            raise ValueError('Early DSI timing and the full scanout record disagree')
        report['full_scanout_cross_checked'] = True
    return report


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('capture', type=Path)
    parser.add_argument('--boot-tag', required=True)
    parser.add_argument('--te', type=int, choices=(0, 1, 2), required=True,
                        help='0 selects manual CTL_START with external TE')
    parser.add_argument('--full-analysis', type=Path)
    args = parser.parse_args()
    try:
        # Only the initial 30 textual frames are examined. Leave binary screen
        # and panic packets untouched even if they contain a matching token.
        with args.capture.open('rb') as capture:
            data = capture.read(PROGRESS_LIMIT * LINE_LIMIT + len(LINE_START))
        full = json.loads(args.full_analysis.read_text()) if args.full_analysis else None
        output = inspect(data, args.boot_tag, args.te, full=full)
    except (KeyError, TypeError, ValueError, OSError) as error:
        parser.exit(1, f'{error}\n')
    output['capture_prefix_sha256'] = hashlib.sha256(data).hexdigest()
    print(json.dumps(output, indent=2))


if __name__ == '__main__':
    main()
