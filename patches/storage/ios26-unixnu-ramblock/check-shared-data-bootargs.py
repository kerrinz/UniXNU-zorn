#!/usr/bin/env python3
"""Verify only the reviewed configuration delta and its failure boundaries."""
import argparse
import copy
import json
from pathlib import Path
import runpy
import tomllib

HERE = Path(__file__).resolve().parent
api = runpy.run_path(str(HERE / 'shared-data-bootargs.py'))


def rejected(function, *args):
    try:
        function(*args)
    except (ValueError, UnicodeEncodeError):
        return
    raise AssertionError('Malformed or unrecorded input was accepted')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--menu', type=Path, required=True)
    parser.add_argument('--out', type=Path, required=True)
    args = parser.parse_args()
    before = tomllib.loads(args.menu.read_text())['entry'][0]['args']
    control = api['record'](before)
    after = control['after']
    expected = before.split()
    expected.remove('keepsyms=1')
    assert after.split() == expected + [api['ARGUMENT']]
    api['validate'](control, after)
    api['validate'](None, before)
    rejected(api['validate'], None, after)
    rejected(api['transform'], after)
    rejected(api['transform'], before + ' ' + api['ARGUMENT'] + '=0')
    rejected(api['transform'], before.replace('keepsyms=1', 'keepsyms=1 keepsyms=1', 1))
    rejected(api['transform'], before.replace('rootdev=md0', 'rd=md0'))
    rejected(api['transform'], before + ' test=' + 'x' * 1000)
    for token in api['REQUIRED']:
        rejected(api['transform'], before.replace(token, token + '0', 1))
        rejected(api['transform'], before + ' ' + token)
    for key in ('implementation', 'origin'):
        changed = copy.deepcopy(control)
        changed[key]['sha256'] = '0' * 64
        rejected(api['validate'], changed, after)
    changed = copy.deepcopy(control)
    changed['after'] = after.replace('zorn_wdt=1', 'zorn_wdt=0')
    rejected(api['validate'], changed, changed['after'])
    result = dict(passed=True, menu=api['pin'](args.menu), control=control,
                  before_bytes=len(before.encode('ascii')), after_bytes=len(after.encode('ascii')),
                  scope='Configuration and archive admission only; no device or native identity claim')
    with args.out.open('x') as stream:
        json.dump(result, stream, indent=2)
        stream.write('\n')
    print('PASS: exact shared-volume argument delta, retained watchdog/GPU tokens, bounds and input pins')


if __name__ == '__main__':
    main()
