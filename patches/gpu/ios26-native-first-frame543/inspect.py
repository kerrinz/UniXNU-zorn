"""Decode immediate native admission and the last measured ordinary fast interval."""
import re


def inspect(raw, tag):
    if len(raw) > 119808 or not re.fullmatch(r'[0-9a-f]{32}', tag):
        raise ValueError('Invalid archive or boot identity')
    prefix = f'K80 GPU PROGRESS {tag} seq='.encode()
    values = None
    copies = 0
    for row in raw.splitlines(keepends=True):
        if not row.startswith(prefix):
            break
        if b',af543=' not in row:
            continue
        match = re.search(rb',af543=([0-9a-f]{1,8}(?:/[0-9a-f]{1,8}){7})(?=,|\r\n)', row)
        if not match or row.count(b',af543=') != 1 or len(row) > 3072 or not row.endswith(b'\r\n'):
            raise ValueError('Malformed native admission record')
        current = tuple(int(word, 16) for word in match[1].split(b'/'))
        if values is not None and current != values:
            raise ValueError('Native admission record changed')
        copies += 1
        values = current
    if values is None:
        return None
    admit, armed, start, end, interface, mdp, before, after = values
    if not 0 < admit <= armed <= start < end < 300000000 or not 990000 <= end-start <= 1500000:
        raise ValueError('Invalid native admission or sample timestamps')
    return dict(copies=copies, admit_us=admit, armed_us=armed, transition_us=armed-admit,
                two_te=dict(start_us=start, stop_us=end, interface_delta=interface, mdp_delta=mdp,
                            copied_before=before, copied_after=after, copied_delta=(after-before) % 2**32),
                physical_ui_fps_measured=False)
