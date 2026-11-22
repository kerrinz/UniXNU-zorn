#!/usr/bin/env python3
"""Review a sustained-scanout K80 candidate without admitting a device run."""

import argparse
import json
from pathlib import Path
import re
import runpy
import subprocess
from tempfile import TemporaryDirectory


HERE = Path(__file__).resolve().parent


def compiled_unit(legacy, ledger, unit, names):
    require, pin = legacy['require'], legacy['pin']
    objects = [Path(path) for path in ledger if re.fullmatch(r'\d+-'+unit+r'\.(?:cpo|o)', Path(path).name)]
    require(len(objects) == 1, f'Expected one linked object for {unit}')
    obj = objects[0]
    dependencies = obj.with_suffix('.d')
    sources = {}
    for name in names:
        hits = {Path(path) for path in dependencies.read_text().split() if Path(path).name == name}
        require(len(hits) == 1, f'Expected one resolved {name} dependency for {unit}')
        sources[name] = pin(hits.pop())
    return dict(object=pin(obj, ledger[str(obj)]), dependencies=pin(dependencies),
                recipe=pin(obj.with_name(obj.name+'.command.json')), sources=sources)


def sustained_policy(legacy, receipt, pair_path, cadence):
    pin, require, read, pinned = (legacy[name] for name in ('pin','require','load','pinned'))
    sustained = 'ZornSustainedScanout400.h'
    sync = 'ZornScreenProbeSync401.h'
    stage = 'ZornScaledStageTrace408.h'
    units = {}
    for unit, headers in (('ZornUiSceneService269',(sustained,sync)),
                          ('MiniIOMobileFramebuffer',(sustained,stage)),
                          ('ZornUfsOwner26',(sustained,stage))):
        units[unit] = compiled_unit(legacy, receipt['link_objects'], unit, (unit+'.cpp',*headers))
    scene = units['ZornUiSceneService269']
    display = units['MiniIOMobileFramebuffer']['sources']
    cdc = units['ZornUfsOwner26']['sources']
    require(scene['sources'][sustained]['sha256'] == display[sustained]['sha256'] == cdc[sustained]['sha256']
            and display[stage]['sha256'] == cdc[stage]['sha256'], 'Sustained/staging headers differ across linked units')
    require('-DZORN_SCANOUT_TEST_TE='+str(cadence) in read(scene['recipe']['path'])['arguments'],
            'Linked scene cadence differs')
    header = Path(scene['sources'][sustained]['path']).read_text()
    fields = ('DurationUs', 'MaxAttempts', 'WatchReserveUs')
    values = {name:int(value) for name,value in re.findall(r'constexpr uint32_t (\w+) = (\d+);', header)}
    require(set(fields) <= values.keys(), 'Sustained scanout constants are unavailable')
    scene_text = Path(scene['sources']['ZornUiSceneService269.cpp']['path']).read_text()
    framebuffer_text = Path(display['MiniIOMobileFramebuffer.cpp']['path']).read_text()
    cdc_text = Path(cdc['ZornUfsOwner26.cpp']['path']).read_text()
    stage_default = re.search(r'TUNABLE\(uint32_t, gScaledStage408, "fb_stage_scaled", ([01])\);', framebuffer_text)
    require(stage_default is not None and 'ZornSustainedScanout400::DurationUs' in framebuffer_text
            and 'ZornSustainedScanout400::WatchReserveUs' in scene_text
            and '",ls400=' in cdc_text and '",st408=' in cdc_text, 'Linked sustained paths differ')

    pair_pin = pin(pair_path)
    pair = read(pair_pin['path'])
    pair_tools = runpy.run_path(str(HERE/'inspect-ios26-screen-probe-window.py'))
    require(pair['K80_sync_version'] == 401 and pair['wire_version'] == 3 and pair['installed'] is False,
            'Expected the retained, uninstalled ScreenProbe pair')
    require(pinned(pair['schedule_header'])['sha256'] == scene['sources'][sync]['sha256'],
            'K80 app and linked scene schedule headers differ')
    apps = {}
    for role in ('K80_arm64e', 'reference_arm64'):
        pair_tools['load_build'](pair, role)
        build = pinned(pair['builds'][role])
        app = read(build['path'])
        require(app['signed'] is False and app['aligned_K80_schedule'] == (role == 'K80_arm64e'),
                'ScreenProbe launch/build contract differs')
        apps[role] = dict(build=build, files={name:pinned(app[name])
                                            for name in ('executable','info_plist','metallib')})
    return units, dict(live_scanout_us=values['DurationUs'], attempts_limit=values['MaxAttempts'],
                       watchdog_reserve_us=values['WatchReserveUs'], expected_cdc_field='ls400',
                       optional_same_session_cdc_field='st408', staging_default_enabled=stage_default[1]=='1',
                       screen_probe=dict(pair=pair_pin, build_id=pair['build_id'], apps=apps,
                                         device_installation_verified=False,
                                         foreground_auto_launch_verified=False))


def review(candidate_path, history_path, root_proof, pair_path):
    tools = runpy.run_path(str(HERE/'review-ios26-render-artifact.py'))
    pin, read, pinned, require = (tools[name] for name in ('pin','load','pinned','require'))
    candidate, history = pin(candidate_path), pin(history_path)
    evidence, old = read(candidate['path']), read(history['path'])
    reference = pinned(old['release_artifact_reviews']['v384'])
    retained_inputs = read(reference['path'])['inputs']
    source = read(pinned(evidence['source_binding'])['path'])
    firmware = pinned(retained_inputs['retained_record'])
    bundle = pinned(retained_inputs['historical_bundle'])
    retained = read(pinned(read(firmware['path'])['exact_package'])['path'])
    verify_result = evidence.get('verify_result', evidence.get('verified_offline'))
    verified = read(pinned(verify_result)['path'])
    label = re.fullmatch(r'k80-gpu-v(\d+)-[a-z0-9-]+-([0-9a-f]{32})', Path(verified['source']).parent.name)
    require(label is not None and label[2] == evidence['boot_tag'], 'Verified build directory identity differs')
    version = int(label[1])
    proof = pin(root_proof)
    proof_data = read(proof['path'])
    image = Path(retained['root']['image'])
    require(proof_data['stat_mtime_ns'] == image.stat().st_mtime_ns,
            'Retained root modification time differs from the fresh rehash')
    require(version >= 408 and evidence.get('version', version) == version
            and evidence['os_profile'] == 'iOS 26.6.2 (23G90)'
            and type(source['live_te']) is int and source['live_te'] in (1, 2)
            and evidence['device_ready'] is False,
            'Unexpected sustained scanout candidate profile')
    normalized = dict(evidence, version=version, profile=tools['PROFILE'], live_te=source['live_te'],
                      root_image_bound_by_parent=retained['root'], verify_result=verify_result)
    with TemporaryDirectory(prefix='zorn-sustained-review-') as scratch:
        projected = Path(scratch)/'candidate.json'
        projected.write_text(json.dumps(normalized))
        report = tools['review'](projected, Path(firmware['path']), Path(bundle['path']), root_proof)

    report['inputs'].update(candidate_record=candidate, historical_preflight=history,
                            historical_v384_artifact_review=reference)
    report['root_image']['rehash_mtime_checked'] = True
    receipt = read(report['inputs']['link_receipt']['path'])
    units, policy = sustained_policy(tools, receipt, pair_path, source['live_te'])
    log = report['root_layout']['native_log']
    policy.update(log_absolute_lba=log['absolute_lba'], log_blocks=log['blocks'])
    report['evidence_window'] = policy
    report['native'].update(sustained_units=units)
    report['deferred_device_checks'] += [
        'Approved application installation and foreground launch on K80 and Sheng',
        'K80 schedule availability in the app sandbox and matching ScreenProbe/CDC/video capture',
    ]
    return report


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for option in ('candidate-evidence', 'historical-preflight', 'root-proof', 'screen-probe-pair'):
        parser.add_argument('--'+option, type=Path, required=True)
    args = parser.parse_args()
    try:
        report = review(args.candidate_evidence, args.historical_preflight, args.root_proof, args.screen_probe_pair)
    except (KeyError, TypeError, ValueError, OSError, subprocess.CalledProcessError) as error:
        parser.exit(1, f'{error}\n')
    print(json.dumps(report, indent=2))


if __name__ == '__main__':
    main()
