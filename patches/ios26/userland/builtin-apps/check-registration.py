#!/usr/bin/env python3
"""Check the actual registrar results in a journal-replayed local K80 Data snapshot."""

import argparse
import hashlib
import json
from pathlib import Path
import plistlib
import re
import runpy

GPU = Path(__file__).resolve().parents[3] / 'gpu/ios26-screen-probe-foreground446'
APPS = {'com.apple.calculator': '/Applications/Calculator.app',
        'com.apple.weather': '/Applications/Weather.app'}
APP_ROW = re.compile(r'^\d+\.\d+ APP (\S+) registered=([01]) valid=([01]) path=(.*)$')
DATA_PATH = re.compile(r'^/private/var/containers/Bundle/Application/[0-9A-Fa-f-]{36}/([^/]+\.app)$')
ATTEMPT_ROW = re.compile(r'^\d+\.\d+ PLACEHOLDER (\S+) accepted=([01]) resolved=(.*)$')


def digest(path):
    with path.open('rb') as stream:
        return hashlib.file_digest(stream, 'sha256').hexdigest()


def matching_bundle(bundle, identifier, executable_sha256):
    info = bundle/'Info.plist'
    if (bundle.resolve() != bundle or not bundle.is_dir()
            or info.resolve() != info or not info.is_file()):
        return False
    metadata = plistlib.loads(info.read_bytes())
    exe = metadata.get('CFBundleExecutable')
    if metadata.get('CFBundleIdentifier') != identifier or not isinstance(exe, str) or Path(exe).name != exe:
        return False
    path = bundle/exe
    return path.resolve() == path and path.is_file() and digest(path) == executable_sha256


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--snapshot', type=Path, required=True, help='verified template-proof.json')
    parser.add_argument('--build', type=Path, required=True, help='exact Houji registrar build-result.json')
    parser.add_argument('--out', type=Path, required=True)
    parser.add_argument('--staging-composition', type=Path,
                        help='original app SHA-256 pins for the stock Data staging trial')
    args = parser.parse_args()
    staging = json.loads(args.staging_composition.read_text()) if args.staging_composition else None
    proof = json.loads(args.snapshot.read_text())
    build = json.loads(args.build.read_text())
    parent = args.snapshot.resolve(strict=True).parent
    image = parent / 'journal-replay.hfsx'
    if not proof['journal_replay_on_local_clone'] or digest(image) != proof['inspected_image_sha256']:
        raise ValueError('Exact replayed local snapshot needed')
    mount = runpy.run_path(str(GPU / 'stage-root.py'))['donor_image']
    out = args.out.resolve()
    out.mkdir()
    with mount(image, out/'readonly', owners=False) as volume:
        library = volume / 'mobile/Library'
        log = library / 'Logs/UniXNU-system-apps.log'
        body = log.read_bytes()
        setup = plistlib.loads((library/'Preferences/com.apple.purplebuddy.plist').read_bytes())
        migration = {}
        for name in ('com.apple.migration.plist', 'com.apple.DataMigration.plist'):
            preference = library/'Preferences'/name
            if preference.is_file():
                migration[name] = plistlib.loads(preference.read_bytes()).get('LastSystemVersion')
        staged = {}
        installed = {}
        if staging:
            stage_log = volume/'db/zorn-stock-app-staging.log'
            stage_lines = stage_log.read_text().splitlines() if stage_log.is_file() else []
            for identifier, app in APPS.items():
                name = Path(app).name
                pinned = staging['apps'][name]['actual']
                payload = volume/'staged_system_apps'/name
                staged[identifier] = dict(in_staging_directory=payload.is_dir(),
                    staging_executable_matches=matching_bundle(payload, identifier, pinned),
                    helper_reported_publication=f'published {name}' in stage_lines)
                matches = []
                path = volume/'containers/Bundle/Application'
                if path.is_dir():
                    for bundle in path.glob('*/'+name):
                        if matching_bundle(bundle, identifier, pinned):
                            matches.append('/private/var/' + str(bundle.relative_to(volume)))
                installed[identifier] = matches

    lines = body.decode('utf-8').splitlines()
    fresh = bool(lines and re.fullmatch(
        rf'\d+\.\d+ START manifest={re.escape(build["manifest"])} uid=501', lines[0]))
    if not fresh:
        raise ValueError('Recovered registrar log does not carry the candidate manifest')
    rows = {}
    attempts = {}
    for line in lines:
        if row := APP_ROW.fullmatch(line):
            bundle, registered, valid, path = row.groups()
            rows[bundle] = dict(registered=registered == '1', valid=valid == '1', path=path)
        elif attempt := ATTEMPT_ROW.fullmatch(line):
            bundle, accepted, path = attempt.groups()
            attempts[bundle] = dict(accepted=accepted == '1', resolved_path=path)
    observed = {}
    for name, expected in APPS.items():
        row = rows.get(name)
        matches = installed.get(name, [])
        verified_system_path = bool(row and row['registered'] and row['valid'] and row['path'] == expected)
        verified_data_path = bool(row and row['valid'] and DATA_PATH.fullmatch(row['path'])
                                  and row['path'] in matches and len(matches) == 1)
        observed[name] = dict(expected_path=expected, attempt=attempts.get(name), record=row,
                              verified=verified_system_path or verified_data_path)
        if staging:
            observed[name].update(staging=staged[name], verified_original_data_bundles=matches)

    result = dict(scope=proof['run'], candidate_manifest=build['manifest'],
                  log_sha256=hashlib.sha256(body).hexdigest(),
                  setup_preserved=setup.get('SetupDone') is True and setup.get('SetupFinishedAllSteps') is True,
                  mobile_migration_versions=migration,
                  direct_attempts=attempts, registered_count=sum(x['registered'] for x in rows.values()),
                  actual=observed, launches_proven=False)
    if staging:
        result['staging_helper_log'] = stage_lines
    (out/'registration.json').write_text(json.dumps(result, indent=2)+'\n')
    print(json.dumps({k:v for k,v in result.items() if k != 'direct_attempts'}, indent=2))


if __name__ == '__main__':
    main()
