#!/usr/bin/env python3
"""Build a standalone, unsigned screen probe from the retained v193 shader."""

import argparse
import hashlib
import json
from pathlib import Path
import plistlib
import shutil
import subprocess


HERE = Path(__file__).resolve().parent
# Authored shader used by the actual v193 Metal probe. See the retained build receipt.
SHADER = '742a5941f50db8f0496b20c46ac01cf014f0a4bcc4944d75b1748d763a74247c'


def pin(path):
    with path.open('rb') as stream:
        return dict(path=str(path.resolve()), bytes=path.stat().st_size,
                    sha256=hashlib.file_digest(stream, 'sha256').hexdigest())


def info_plist():
    scene = {'UISceneConfigurationName': 'Screen Probe', 'UISceneDelegateClassName': 'ScreenProbeScene'}
    return {
        'CFBundleDisplayName': 'Screen Probe',
        'CFBundleExecutable': 'ScreenProbe',
        'CFBundleIdentifier': 'org.unixnu.screen-probe',
        'CFBundlePackageType': 'APPL',
        'CFBundleShortVersionString': '1.0',
        'CFBundleVersion': '1',
        'UIRequiredDeviceCapabilities': ['metal'],
        'UIDeviceFamily': [1, 2],
        'UILaunchScreen': {},
        'CADisableMinimumFrameDurationOnPhone': True,
        'UIApplicationSceneManifest': {
            'UIApplicationSupportsMultipleScenes': False,
            'UISceneConfigurations': {'UIWindowSceneSessionRoleApplication': [scene]},
        },
    }


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--metallib', required=True, type=Path, help='retained zorn-metal-probe193.metallib')
    parser.add_argument('--out', required=True, type=Path)
    parser.add_argument('--arch', choices=('arm64e', 'arm64'), default='arm64e')
    args = parser.parse_args()
    source_library = pin(args.metallib)
    if source_library['sha256'] != SHADER:
        parser.error('The shader differs from the recorded v193 build')
    app = args.out.resolve() / 'ScreenProbe.app'
    args.out.mkdir()
    app.mkdir()
    (app / 'Info.plist').write_bytes(plistlib.dumps(info_plist()))
    binary = app / 'ScreenProbe'
    clang = Path(subprocess.check_output(['xcrun', '--sdk', 'iphoneos', '--find', 'clang++'], text=True).strip())
    sdk = subprocess.check_output(['xcrun', '--sdk', 'iphoneos', '--show-sdk-path'], text=True).strip()
    target = f'{args.arch}-apple-ios26.0'
    command = [str(clang), '-target', target, '-isysroot', sdk, '-std=c++17', '-fobjc-arc',
               '-Wall', '-Wextra', '-Werror', '-O2', '-Wl,-no_adhoc_codesign',
               '-framework', 'Metal', '-framework', 'QuartzCore', '-framework', 'UIKit',
               '-framework', 'CoreGraphics', '-framework', 'Foundation',
               str(HERE / 'ScreenProbe.mm'), '-o', str(binary)]
    subprocess.run(command, check=True)
    packaged = app / 'ScreenProbe.metallib'
    shutil.copyfile(args.metallib, packaged)
    bound = pin(packaged)
    if bound['sha256'] != source_library['sha256']:
        raise ValueError('The copied shader differs')
    receipt = {
        'target': target, 'sdk': sdk, 'compiler': pin(clang),
        'sdk_build': subprocess.check_output(['xcrun', '--sdk', 'iphoneos', '--show-sdk-build-version'],
                                            text=True).strip(),
        'compile': command, 'metallib': bound, 'retained_metallib': source_library, 'executable': pin(binary),
        'info_plist': pin(app / 'Info.plist'), 'signed': False, 'phone_access': False,
        'sources': [pin(HERE / name) for name in ('ScreenProbe.mm', 'ScreenProbeGeometry.h',
                                                  'ScreenProbeRender.h', 'build.py')],
    }
    (args.out / 'build.json').write_text(json.dumps(receipt, indent=2) + '\n')
    print(binary)


if __name__ == '__main__':
    main()
