#!/usr/bin/env python3
"""Read native LaunchServices evidence from a verified local Recovery snapshot."""

import argparse
import json
from pathlib import Path
import plistlib
import re
import runpy
import stat
import subprocess

HERE = Path(__file__).resolve().parent
STAGE_ROOT = HERE.parents[1]/'gpu/ios26-screen-probe-foreground446/stage-root.py'
MOUNT = runpy.run_path(str(STAGE_ROOT))['donor_image']
PIN = runpy.run_path(str(HERE/'build-view.py'))['pin']
APPS = re.compile(r'\bcom\.apple\.(calculator|weather|preferences|mobileslideshow)(?![\w.-])'
                  r'|/Applications/(?:Calculator|Weather|Preferences|Photos|MobileSlideShow)\.app\b'
                  r'|/System/Library/AppPlaceholders/(?:Calculator|Weather)\.app\b', re.I)
LS_STATE = re.compile(r'\bdatabase\b|\bcsstore\b|\bApplications\b|\brebuild\b|\bscan(?:ned|ning)?\b', re.I)
PARENTS = ('mobile/Containers/Data/InternalDaemon', 'containers/Data/InternalDaemon', 'containers/Data/System')
STOCK_IDS = ('com.apple.Preferences', 'com.apple.mobileslideshow', 'com.apple.calculator', 'com.apple.weather')
APP_INSPECTION = re.compile(
    r'([^/\s]+)/[^:\n]+(?::[0-9]+){4}:(begin|end) inspect ([A-Za-z][A-Za-z0-9]*)')
SCAN_DIRECTORY = re.compile(
    r'Scanned ([0-9]+) apps in (/[^\n]+)$')
GRAPHICS = ('(process == "kernel" OR process == "backboardd" OR process == "SpringBoard") AND '
            '(eventMessage CONTAINS[c] "Adreno" OR eventMessage CONTAINS[c] "Metal" OR '
            'eventMessage CONTAINS[c] "GPU" OR eventMessage CONTAINS[c] "icon model")')
INSTALLER = ('(process == "installd" OR process == "installcoordinationd" OR '
             'process == "migrationpluginwrapper" OR process == "com.apple.migrationpluginwrapper" '
             'OR process == "com.apple.datamigrator") AND (eventMessage CONTAINS[c] "com.apple.calculator" '
             'OR eventMessage CONTAINS[c] "com.apple.weather" OR eventMessage CONTAINS[c] "staged_system_apps")')
TRUST = ('process == "kernel" AND (eventMessage CONTAINS[c] "trust cache" '
         'OR eventMessage CONTAINS[c] "trustcache")')
USER_BOOTSTRAP = (
    '(process == "launchd" AND (eventMessage CONTAINS[c] "usermanagerd" '
    'OR eventMessage CONTAINS[c] "keybagd" OR eventMessage CONTAINS[c] "init_data_protection" '
    'OR eventMessage CONTAINS[c] "boot task")) '
    'OR process == "mkbinit" OR process == "init_data_protection" '
    'OR ((process == "usermanagerd" OR process == "keybagd") '
    'AND (eventMessage CONTAINS[c] "persona.kb" OR eventMessage CONTAINS[c] "usersession.kb" '
    'OR eventMessage CONTAINS[c] "getUserSessionKeybagData" '
    'OR eventMessage CONTAINS[c] "NO Persona Session found" '
    'OR eventMessage CONTAINS[c] "Fetch persona failed with error" '
    'OR eventMessage CONTAINS[c] "No persona Entries to return" '
    'OR eventMessage CONTAINS[c] "userKeybagOpaqueData" OR eventMessage CONTAINS[c] "NO PERSONAL PERSONA" '
    'OR eventMessage CONTAINS[c] "atomically swap" OR eventMessage CONTAINS[c] "AppleKeyStore")) '
    'OR (process == "kernel" AND (eventMessage CONTAINS[c] "MiniAppleKeyStore:" '
    'OR eventMessage CONTAINS[c] "K80 signed HFS root"))'
)

LAYOUT_FALLBACK = ('process == "SpringBoard" AND subsystem == "com.apple.SpringBoard" AND '
                   '(eventMessage BEGINSWITH "Representation of folder should contain lists:" OR '
                   'eventMessage == "icon state was corrupt; reverting to the default platform state")')


def read_events(diagnostics, predicate):
    log = subprocess.run(['/usr/bin/log', 'show', '--directory', diagnostics, '--style', 'ndjson',
                          '--info', '--debug', '--predicate', predicate],
                         capture_output=True, text=True, check=True, timeout=180)
    return [json.loads(line) for line in log.stdout.splitlines() if line]


def icon_state(volume):
    def values(node):
        if isinstance(node, dict):
            for value in node.values():
                yield from values(value)
        elif isinstance(node, list):
            for value in node:
                yield from values(value)
        elif isinstance(node, str):
            yield node.casefold()

    springboard = volume/'mobile/Library/SpringBoard'
    observed = {}
    for name in ('IconState.plist', 'DesiredIconState.plist'):
        candidate = springboard/name
        if candidate.resolve() == candidate and candidate.is_file():
            icons = plistlib.loads(candidate.read_bytes())
            tokens = set(values([icons.get('iconLists', []), icons.get('buttonBar', [])]))
            observed[name] = {app: app.casefold() in tokens for app in STOCK_IDS}
    return observed


def keybag_files(volume):
    result = {}
    directory = volume / 'keybags'
    if directory.resolve() != directory:
        raise ValueError('Expected the Data keybags directory without a symlink')
    for name in ('persona.kb', 'usersession.kb', 'systembag.kb'):
        try:
            attributes = (directory / name).lstat()
        except FileNotFoundError:
            result[name] = None
            continue
        if not stat.S_ISREG(attributes.st_mode):
            raise ValueError(f'Unexpected Data keybag file type: {name}')
        result[name] = dict(bytes=attributes.st_size, inode=attributes.st_ino,
                            mtime_ns=attributes.st_mtime_ns)
    return result


def stock_scan_summary(events):
    """Describe native scan evidence without treating placeholder success as registration."""
    identifiers = {app.casefold(): app for app in STOCK_IDS}
    inspections = {app: [] for app in STOCK_IDS}
    directories = []
    rebuild = []
    for row in events:
        message = row.get('eventMessage') or ''
        timestamp = row.get('machTimestamp')
        if row.get('category') == 'TransactionLog':
            if match := APP_INSPECTION.fullmatch(message):
                app, phase, kind = match.groups()
                if app.casefold() in identifiers:
                    inspections[identifiers[app.casefold()]].append(
                        dict(machTimestamp=timestamp, phase=phase, kind=kind))
            elif message.endswith(('Force rebuilding LaunchServices database',
                                   'Finished rebuilding LaunchServices database')):
                rebuild.append(dict(machTimestamp=timestamp,
                                    phase='finish' if 'Finished' in message else 'begin'))
        elif 'MIFilesystemScanner _scanAppsDirectory:withError:' in message:
            if match := SCAN_DIRECTORY.search(message):
                count, path = match.groups()
                directories.append(dict(machTimestamp=timestamp, count=int(count), directory=path))
    return dict(rebuild_events=rebuild, directory_scans=directories, bundle_inspections=inspections)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--snapshot', type=Path, required=True)
    parser.add_argument('--previous', type=Path, help='native report from the immediately preceding snapshot')
    parser.add_argument('--out', type=Path, required=True)
    parser.add_argument('--inspect-stock-trust', action='store_true',
                        help='include native trust cache messages from the current boot')
    parser.add_argument('--inspect-user-bootstrap', action='store_true',
                        help='include native keybag and user bootstrap messages from the current boot')
    parser.add_argument('--inspect-migration', action='store_true',
                        help='include native DataMigration XPC service and plugin wrapper events from the current boot')
    parser.add_argument('--retain-native-events', action='store_true',
                        help='retain complete current-boot lsd and installer events for error context')
    args = parser.parse_args()
    if (args.inspect_stock_trust or args.inspect_user_bootstrap or args.inspect_migration
            or args.retain_native_events) and not args.previous:
        parser.error('Current-boot diagnostics require the immediately preceding native report')
    proof = json.loads(args.snapshot.read_text())
    image = args.snapshot.resolve().with_name('journal-replay.hfsx')
    if not proof['journal_replay_on_local_clone'] or not proof['read_only_mount'] or (
            PIN(image)['sha256'] != proof['inspected_image_sha256']):
        raise ValueError('Expected the verified local journal-replayed Data snapshot')
    previous = json.loads(args.previous.read_text()) if args.previous else None
    out = args.out.resolve()
    out.mkdir()
    with MOUNT(image, out/'readonly', owners=False) as volume:
        caches = []
        for name in PARENTS:
            parent = volume/name
            for entry in parent.glob('*/Library/Caches/com.apple.LaunchServices-*'):
                if entry.resolve() == entry and entry.is_file():
                    caches.append(dict(directory=name, name=entry.name, inode=entry.stat().st_ino,
                                       sha256=PIN(entry)['sha256']))
        setup = plistlib.loads((volume/'mobile/Library/Preferences/com.apple.purplebuddy.plist').read_bytes())
        icons = icon_state(volume)
        diagnostics = volume/'db/diagnostics'
        if diagnostics.resolve() != diagnostics or not diagnostics.is_dir():
            raise ValueError('Expected the local native unified log directory')
        lsd = read_events(diagnostics, 'process == "lsd"')
        graphics = read_events(diagnostics, GRAPHICS)
        installers = read_events(diagnostics, INSTALLER) if previous else []
        if args.retain_native_events:
            installer_context = read_events(diagnostics,
                'process == "installd" OR process == "installcoordinationd" OR '
                'process == "com.apple.datamigrator" OR process == "migrationpluginwrapper" OR '
                'process == "com.apple.migrationpluginwrapper"')
        if args.inspect_migration:
            migration = read_events(diagnostics, 'process == "com.apple.datamigrator" OR '
                                    'process == "com.apple.migrationpluginwrapper" OR process == "migrationpluginwrapper"')
        trust = read_events(diagnostics, TRUST) if args.inspect_stock_trust else []
        user_bootstrap = read_events(diagnostics, USER_BOOTSTRAP) if args.inspect_user_bootstrap else []
        if args.inspect_user_bootstrap:
            keybags = keybag_files(volume)
            layout_events = read_events(diagnostics, LAYOUT_FALLBACK)

    boots = set()
    selected = []
    service_state = []
    for row in lsd:
        boot = row.get('bootUUID')
        message = row.get('eventMessage', '')
        if not boot:
            continue
        boots.add(boot)
        event = {key: row.get(key) for key in ('bootUUID', 'machTimestamp', 'subsystem',
                                               'category', 'eventMessage')}
        if APPS.search(message):
            selected.append(event)
        if LS_STATE.search(message):
            service_state.append(event)
    if not boots:
        raise ValueError('No native lsd boot identifiers in this snapshot')
    diagnostic_boots = boots | {row['bootUUID'] for row in graphics if row.get('bootUUID')}
    fresh = sorted(diagnostic_boots - set(previous['diagnostic_boot_uuids'])) if previous else []
    def current(events):
        return [{k: row.get(k) for k in ('bootUUID', 'machTimestamp', 'processImagePath', 'eventMessage')}
                for row in events if len(fresh) == 1 and row.get('bootUUID') == fresh[0]]

    report = dict(scope=proof['run'], snapshot=PIN(args.snapshot.resolve()),
                  skipsetup=all(setup.get(key) is True for key in ('SetupDone', 'SetupFinishedAllSteps')),
                  recorded_home_icons=icons,
                  caches=caches, lsd_boot_uuids=sorted(boots), diagnostic_boot_uuids=sorted(diagnostic_boots),
                  new_diagnostic_boot_uuids=fresh,
                  current_lsd_state=[row for row in service_state if len(fresh) == 1 and row['bootUUID'] == fresh[0]],
                  stock_app_events=selected, current_graphics_events=current(graphics),
                  current_installer_events=current(installers), current_stock_app_events=[
                      row for row in selected if len(fresh) == 1 and row['bootUUID'] == fresh[0]])
    if len(fresh) == 1:
        report['current_stock_scan'] = stock_scan_summary(row for row in lsd if row.get('bootUUID') == fresh[0])
    if args.retain_native_events:
        if len(fresh) != 1:
            raise ValueError('Complete native events require exactly one new diagnostic boot')
        events = out/'native-events.json'
        events.write_text(json.dumps(dict(scope=proof['run'], boot_uuid=fresh[0],
            snapshot=report['snapshot'],
            lsd=[row for row in lsd if row.get('bootUUID') == fresh[0]],
            installer=[row for row in installer_context if row.get('bootUUID') == fresh[0]]), indent=2) + '\n')
        report['native_events'] = PIN(events)
    if args.inspect_stock_trust:
        report['current_kernel_trust_events'] = current(trust)
    if args.inspect_migration:
        report['current_migration_events'] = current(migration)
    if args.inspect_user_bootstrap:
        report['current_user_bootstrap_events'] = current(user_bootstrap)
        report['data_keybag_files'] = keybags
        if len(fresh) == 1:
            # A fallback can refer to a widget layout. Preserve the thread and
            # message template without exporting the folder representation.
            report['current_layout_fallback_events'] = [
                {k: row[k] for k in ('bootUUID', 'machTimestamp', 'processID', 'threadID', 'formatString')}
                for row in layout_events if row.get('bootUUID') == fresh[0]]
    (out/'native-app-state.json').write_text(json.dumps(report, indent=2) + '\n')
    print(out/'native-app-state.json')


if __name__ == '__main__':
    main()
