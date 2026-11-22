"""Read a restored native GOP sample with no preceding manual transfer session."""
import re


def inspect(wire, tag):
    if len(wire) > 119808 or not re.fullmatch('[0-9a-f]{32}', tag):
        raise ValueError('Invalid K80 archive or tag')
    rows = wire.split(b'\r\n')
    record = None
    copies = 0
    prefix = b'K80 GPU PROGRESS ' + tag.encode() + b' seq='
    for seq, row in enumerate(rows):
        if not row.startswith(b'K80 GPU PROGRESS '):
            break
        if not row.startswith(prefix + str(seq).encode() + b',') or seq >= 30 or len(row) > 3070:
            raise ValueError('Invalid native owner progress sequence')
        if any(label in row for label in (b',ls521=', b',ov521=', b',pc523=')):
            raise ValueError('Unexpected manual presentation on the direct native path')
        if b',au521=' not in row:
            continue
        match = re.search(rb',au521=([0-9a-f]{1,8}(?:/[0-9a-f]{1,8}){6})(?=,|$)', row)
        if not match or row.count(b',au521=') != 1:
            raise ValueError('Invalid restored native register record')
        words = tuple(int(word,16) for word in match[1].split(b'/'))
        if record is not None and record != words:
            raise ValueError('Published native register record changed')
        record = words
        copies += 1
        rows[seq] = row[:match.start()] + row[match.end():]
    if record is None:
        return None, wire
    budget, mode, begin, end, intf, mdp, te = record
    if (budget != 96000000 or mode != 0x8000003c or not 0 < begin < end < 245000000
            or not 990000 <= end-begin <= 1500000):
        raise ValueError('Post-release sample does not match native configuration')
    return dict(config=mode,start_us=begin,stop_us=end,interface_delta=intf,
                mdp_delta=mdp,tear_read_delta=te,copies=copies), b'\r\n'.join(rows)
