"""Bind the two longest presenter waits to verified same-boot per-second DSI counts."""
import argparse
import hashlib
import json
from pathlib import Path
import runpy
import sys

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parents[2] / 'scripts'))
from inspect_ios26_ft313 import split_physical


def inspect(directory):
    def read(name):
        return json.loads((directory / name).read_text())
    report = read('evidence-verified.json')
    pins = read('live-bundle.json')['pins']

    def pinned(role):
        path = Path(pins[role]['path'])
        if hashlib.sha256(path.read_bytes()).hexdigest() != pins[role]['sha256']:
            raise ValueError(f'Digest mismatch for {role}')
        return path

    tag = report['boot_tag']
    raw = (directory / 'trial/cdc.raw').read_bytes()
    if hashlib.sha256(raw).hexdigest() != report['cdc']['sha256']:
        raise ValueError('Raw CDC differs from verified bytes')
    schema = json.loads(pinned('retained_package').read_text())['physical_observer_wire_schema']
    shots = runpy.run_path(str(pinned('restored_shot_decoder')))
    data, _, _ = shots['separate_shots'](raw, tag, schema)
    progress, _, _, partial = split_physical(data, tag, schema)
    if partial:
        raise ValueError('Incomplete physical record')
    api = runpy.run_path(str(pinned('gap_decoder483')))
    # lg483 and pg470 kept their wire layouts when the owner label changed.
    # The previous decoder checks for the owner field before accepting lg483.
    gaps, _ = api['inspect'](progress.replace(b',ls521=', b',ls400='), tag)
    owner = report['long_owner']
    session = owner['sustained']
    elapsed = session['stop_us'] - session['start_us']
    bins = [dict(second=i, duration_us=min(1000000, elapsed-i*1000000), completed_DSI=count)
            for i, (count, _) in enumerate(owner['cadence_bins']) if i*1000000 < elapsed]
    return dict(boot_tag=tag, **api['bind'](gaps, session, dict(bins=bins)))


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('observation', type=Path)
    print(json.dumps(inspect(parser.parse_args().observation), indent=2))
