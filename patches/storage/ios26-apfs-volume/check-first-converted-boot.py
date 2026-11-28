#!/usr/bin/env python3
"""Exercise the generated preboot Data comparison on regular local files only."""
import argparse
import ast
import hashlib
import json
import os
from pathlib import Path
import plistlib
import runpy
import tempfile

from converted_store import LocalStore, STORE, baseline_image

HERE = Path(__file__).resolve().parent
API = runpy.run_path(str(HERE.parent / 'ios26-unixnu-ramblock/persistent-data-recovery.py'))


def load(path):
    return json.loads(Path(path).read_text())


def admission_code(scope):
    tree = ast.parse((scope / 'start.py').read_text())
    # Execute only the actual generated Data decision, before the runner starts
    # the observer or issues a boot. The fixture has no writable transport.
    decision, = [node for node in ast.walk(tree) if isinstance(node, ast.If)
                 and ast.unparse(node.test) in {
                     "'fresh_data_reset' in pins",
                     "'fresh_data_reset' in pins or 'empty_seed_pid1' in pins"}]
    return compile(ast.Module(body=[decision], type_ignores=[]), 'generated Data comparison', 'exec')


def require(condition, message):
    if not condition:
        raise ValueError(message)


class Readback(LocalStore):
    def __init__(self, metadata, stream, fault):
        super().__init__(API, metadata, stream)
        self.fault = fault
        self.first_fence = True
        self.changed = False

    def read(self, device, lba, count):
        if device == API['DEVICE'] and lba in (API['FIRST'] - 1, API['FIRST'] + API['WINDOW_BLOCKS']) and count == 1:
            if lba < API['FIRST'] and self.first_fence:
                self.first_fence = False
            elif lba < API['FIRST'] and self.fault == 'neighbor':
                return bytes([1]) * API['BLOCK']
            return bytes(API['BLOCK'])
        result = super().read(device, lba, count)
        if self.fault == 'payload' and lba > API['FIRST'] + API['BITMAP_BLOCKS'] and not self.changed:
            self.changed = True
            return bytes([result[0] ^ 1]) + result[1:]
        return result


def preferences(volume):
    directory = volume / 'mobile/Library/Preferences'
    if directory.resolve(strict=True) != directory or not directory.is_dir():
        raise ValueError('Expected the retained mobile preference directory')
    rows = {}
    pending = [directory]
    while pending:
        for node in pending.pop().iterdir():
            name = node.relative_to(directory).as_posix()
            if node.is_symlink():
                rows[name] = ['link', os.readlink(node)]
            elif node.is_dir():
                rows[name] = ['directory']
                pending.append(node)
            elif node.is_file():
                rows[name] = ['file', node.stat().st_size, STORE['digest'](node)]
            else:
                raise ValueError('Unexpected special file in mobile preferences')
    buddy = directory / 'com.apple.purplebuddy.plist'
    if rows[buddy.name][0] != 'file' or rows['com.apple.springboard.plist'][0] != 'file':
        raise ValueError('Setup and SpringBoard preferences must be regular files')
    flags = plistlib.loads(buddy.read_bytes())
    if not all(flags.get(key) is True for key in ('SetupDone', 'SetupFinishedAllSteps')):
        raise ValueError('Setup completion flags differ')
    return rows


def compare_preferences(snapshot_path, expected, measured, root):
    raw = load(snapshot_path)
    proof = load(snapshot_path.with_name('template-proof.json'))
    if proof['run'] != expected['source_run'] or proof['image_sha256'] != expected['source_image_sha256']:
        raise ValueError('Preference source differs from the original mounted Recovery snapshot')
    source = snapshot_path.with_name('journal-replay.hfsx') if proof['journal_replay_on_local_clone'] else Path(raw['image'])
    if (source.resolve(strict=True) != source or source.stat().st_mode & 0o222
            or STORE['digest'](source) != proof['inspected_image_sha256']):
        raise ValueError('Inspected source image differs')
    verify = runpy.run_path(str(HERE.parent / 'ios26-unixnu-ramblock/verify-data-snapshot.py'))
    stage = runpy.run_path(str(verify['GPU'] / 'stage-root.py'))
    binding = expected['retained_apfs']
    area = baseline_image(expected, binding, measured)
    with stage['donor_image'](source, root / 'hfsx', owners=False) as mount:
        before = preferences(mount)
    with verify['apfs_image'](area, root / 'apfs', binding, owners=False) as mount:
        after = preferences(mount)
    if before != after:
        raise ValueError('The original and converted preference trees differ')
    contents = json.dumps(before, sort_keys=True, separators=(',', ':')).encode()
    return dict(files=sum(row[0] == 'file' for row in before.values()),
                bytes=sum(row[1] for row in before.values() if row[0] == 'file'),
                tree_sha256=hashlib.sha256(contents).hexdigest(), skipsetup=True,
                springboard_sha256=before['com.apple.springboard.plist'][2])


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ('scope', 'store', 'source-snapshot', 'source-metadata'):
        parser.add_argument('--' + name, type=Path, required=True)
    parser.add_argument('--inspect-preferences', action='store_true', help='compare retained mobile preferences on read-only mounts')
    parser.add_argument('--out', type=Path, help='write the result to a new local JSON file')
    args = parser.parse_args()
    source = load(args.source_snapshot)
    source_metadata = args.source_metadata.read_bytes()
    with Path(source['image']).open('rb') as stream:
        measured = API['save_overlay'](LocalStore(API, source_metadata, stream), source_metadata[:4096],
                                       None, source['page_count'])
        if any(source[k] != v for k, v in measured.items()):
            raise ValueError('Source reader differs from the actual HFSX Recovery capture')
    prefix = args.store.with_name('header-and-bitmap.bin').read_bytes()
    info = load(args.store)
    path = args.scope / 'converted-expected.json'
    expected = load(path)
    code = admission_code(args.scope)
    with tempfile.TemporaryDirectory() as tmp, Path(info['page_area']).open('rb') as stream:
        root = Path(tmp).resolve()
        header = root / 'header'
        header.write_bytes(prefix[:4096])
        pins = {'converted_data_expected': {'archive': path}}
        results = {}
        for case, failure in [('source-header', 'header differs'), ('payload', 'Populated Data pages'),
                              ('neighbor', 'Populated Data pages'), ('target', None)]:
            metadata = source_metadata if case == 'source-header' else prefix
            io = Readback(metadata, stream, case)
            captured = {}
            try:
                exec(code, dict(io=io, pins=pins, header=header, data_api=API, load=load, require=require,
                                validate_data_scope=lambda: True, windows=True, OUT=root,
                                save=lambda p, data, exclusive: captured.update(data)))
            except ValueError as error:
                if not failure or failure not in str(error) or captured:
                    raise
                results[case] = 'rejected'
            else:
                if failure or captured != expected['overlay']:
                    raise AssertionError(f'Unexpected result at {case}')
                target_capture = captured
                area = baseline_image(expected, expected['retained_apfs'], captured)
                if area != Path(info['page_area']):
                    raise AssertionError('Unexpected source for postboot capture')
                results[case] = 'matched'
        try:
            baseline_image(expected, expected['retained_apfs'], measured)
        except ValueError:
            results['foreign-preboot-capture'] = 'rejected'
        else:
            raise AssertionError('HFSX capture accepted for APFS witness comparison')
        try:
            exec(code, dict(io=Readback(prefix, stream, None), data_api=API, header=header,
                            validate_data_scope=lambda: True, require=require, load=load, pins={}))
        except KeyError as error:
            if error.args != ('converted_data_expected',):
                raise
            results['missing-conversion-record'] = 'rejected'
        else:
            raise AssertionError('Converted boot proceeded without its expected APFS record')
        result = dict(host_only=True, source=measured, converted=target_capture, cases=results)
        if args.inspect_preferences:
            result['mobile_preferences'] = compare_preferences(args.source_snapshot.resolve(), expected, target_capture, root)
    if args.out:
        with args.out.open('x') as output:
            json.dump(result, output, indent=2)
            output.write('\n')
    print(json.dumps(result, indent=2))


if __name__ == '__main__':
    main()
