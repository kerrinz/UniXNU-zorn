#!/usr/bin/env python3
"""Rebuild a K80 2-TE display or CDC candidate from its verified release."""

import argparse
from concurrent.futures import ThreadPoolExecutor
import hashlib
import json
import re
from pathlib import Path
import runpy
import shutil
import subprocess
import sys
from types import SimpleNamespace
from uuid import uuid4


HERE = Path(__file__).resolve().parent
REPO = HERE.parents[2]
BASE = REPO / 'docs/evidence/k80-gpu-v437-te-window-reserve-offline-2026-11-20.json'
PROFILE = 'ios-26.6.2-23G90'
REFRESH_ARG = '-DZORN_IOS26_FB_DEFAULT_HZ=120'
OPTICAL_HEADER = 'ZornOpticalPresentMarkers486.h'
DISPLAY = 'MiniIOMobileFramebuffer'
FRAMEBUFFER = DISPLAY + '.cpp'
TABLE_PAGES = 'ZornGen7SmmuTablePages26.cpp'
NATIVE_CACHE_CPU = 'NativeAdrenoCpu.cpp'
DIRECT_SUBMIT = 'direct-runtime/ZornGen7DirectSubmit26.cpp'
DIRECT_SUBMIT_HEADER = 'direct-runtime/ZornGen7DirectSubmit26.h'
DIRECT_VM = 'direct-runtime/ZornGen7DirectVm26.cpp'
HOST_RING = 'ZornGen7HostRing26.cpp'
UFS = "ZornUfsOwner26.cpp"
SCENE = "ZornUiSceneService269.cpp"
VIG_GEOMETRY = 'ZornVigMediaGeometry.h'
SUSTAINED = 'ZornSustainedScanout400.h'
LIVE_SESSION = 'ZornGopLiveSession348.h'
TRANSFER = 'ZornDpuAutoRefreshTransfer340.h'
SCREEN_SCHEDULE = 'ZornScreenProbeSync401.h'
ROOT_READER = 'ZornHfsRoot26.inc'
ROOT_WINDOW = 'ZornRootWindow26.h'
ROOT_PAGES = 'ZornRootReadPages447.inc'
LAUNCH_HEADER = 'ZornScreenProbeLaunch448.h'
LAUNCH_STATE = 'ZornScreenProbeState448.inc'
LAUNCH_STDERR = 'ZornScreenProbeStderr448.inc'
APP_STDERR = 'ZornApplicationStderr26.inc'
JOURNAL_CAPTURE = 'ZornJournalCapture248.inc'
EXEC = 'kern_exec.c'
WRITE = 'sys_generic.c'
SYSCTL = 'kern_newsysctl.c'
EXPECTED_OBJECTS = {'ZornUiSceneService269', 'houji_recovery26', 'ZornUfsOwner26', 'ZornUfsCore26',
                    'ZornHfsRoot26', 'ZornPlatformRecordStart26', 'ZornUsbCdc26'}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('project', type=Path)
    parser.add_argument('--baseline', type=Path, default=BASE)
    parser.add_argument('--patch', type=Path)
    parser.add_argument('--known-metal-root', action='store_true')
    parser.add_argument('--patch-target', choices=(TRANSFER, UFS, FRAMEBUFFER, SCENE, SCREEN_SCHEDULE, ROOT_READER, LAUNCH_HEADER, APP_STDERR, HOST_RING, DIRECT_VM, DIRECT_SUBMIT, TABLE_PAGES, NATIVE_CACHE_CPU, 'MiniIOSurface.cpp', OPTICAL_HEADER),
                        default=TRANSFER)
    parser.add_argument('--thermal-probe', action='store_true')
    parser.add_argument('--root-overlay-receipt', type=Path)
    parser.add_argument('--label', default='v438-two-te-completion-poll')
    args = parser.parse_args()
    if not re.fullmatch(r'v[0-9]+-[a-z0-9-]+', args.label):
        parser.error('Expected a build label of the form vNNN-feature')
    project = args.project.resolve()
    assert project / 'UniXNU-zorn' == REPO
    release = SimpleNamespace(**runpy.run_path(str(REPO / 'scripts/build-ios26-release.py')))
    prior = runpy.run_path(str(HERE.with_name('ios26-scanout-partial-seed385') / 'replay.py'))
    read, write, sha, exact = release.read_json, release.write_json, release.sha256, release.require_hash
    baseline = read(args.baseline.resolve())
    known_metal_root = args.known_metal_root
    if known_metal_root and (args.patch or not args.root_overlay_receipt):
        parser.error('The known Metal root takes only its verified RAM overlay receipt')
    patch = (args.root_overlay_receipt if known_metal_root else args.patch or HERE/'candidate.patch').resolve()
    patched_sources = {args.patch_target}
    recompile_display = bool({FRAMEBUFFER, OPTICAL_HEADER} & patched_sources) or known_metal_root
    thermal_guard = patch == HERE.with_name('ios26-tsens-guard442') / 'candidate.patch'
    cpu_cap = patch == HERE.with_name('ios26-epss-cap443') / 'candidate.patch'
    manual_probe = patch == HERE.with_name('ios26-manual-ctl444') / 'candidate.patch'
    manual_live = patch == HERE.with_name('ios26-manual-live445') / 'candidate.patch'
    foreground = patch == HERE.with_name('ios26-screen-probe-foreground446') / 'schedule.patch'
    root_overlay = patch == HERE.with_name('ios26-screen-probe-ram-root447') / 'candidate.patch'
    launch_trace = patch == HERE.with_name('ios26-screen-probe-launch448') / 'candidate.patch'
    launch_stages = patch == HERE.with_name('ios26-screen-probe-stages449') / 'candidate.patch'
    register_sysctl = patch == HERE.with_name('ios26-screen-probe-sysctl450') / 'candidate.patch'
    volatile_registrar = patch == HERE.with_name('ios26-screen-probe-registration452') / 'launcher.patch'
    registry_settle = patch == HERE.with_name('ios26-registry-settle455') / 'launcher-settle.patch'
    registry_after_plan = patch == HERE.with_name('ios26-registry-after-plan456') / 'launcher-after-plan.patch'
    launcher_entitlements = patch in {
        HERE.with_name('ios26-registry-container-access464') / 'candidate.patch',
        HERE.with_name('ios26-registry-foreground-access466') / 'candidate.patch',
    }
    container_path = patch == HERE.with_name('ios26-registry-container-path465') / 'candidate.patch'
    launcher_delta = volatile_registrar or registry_settle or registry_after_plan or container_path
    refresh_root_pages = (launcher_delta or launcher_entitlements or
                          patch == HERE.with_name('ios26-screen-probe-metadata451') / 'manifest.patch')
    sampled_scanout = patch == HERE.with_name('ios26-sampled-scanout453') / 'candidate.patch'
    horizontal_filter = patch == HERE.with_name('ios26-horizontal-filter460') / 'candidate.patch'
    presenter_workers = patch == HERE.with_name('ios26-presenter-workers469') / 'candidate.patch'
    presenter_issuer = patch == HERE.with_name('ios26-presenter-issuer425') / 'kernel.patch'
    presenter_operation_wake = patch == HERE.with_name('ios26-presenter-operation-wake472') / 'candidate.patch'
    single_preflight = patch == HERE.with_name('ios26-single-fence-preflight536') / 'candidate.patch'
    producer_observation = patch == HERE.with_name('ios26-producer-fence-observation554') / 'candidate.patch'
    pending_observation = producer_observation or patch == HERE.with_name('ios26-pending-fence-observation553') / 'candidate.patch'
    retry_time = pending_observation or patch == HERE.with_name('ios26-present-retry-time552') / 'candidate.patch'
    map_timing = patch == HERE.with_name('ios26-map-timing559') / 'candidate.patch'
    known_image_wb = patch == HERE.with_name('ios26-known-image-wb569') / 'candidate.patch'
    job_release = patch == HERE.with_name('ios26-job-release565') / 'candidate.patch'
    retirement_delay = job_release or patch == HERE.with_name('ios26-retirement-delay563') / 'candidate.patch'
    fence_to_copy = retirement_delay or patch == HERE.with_name('ios26-fence-to-copy561') / 'candidate.patch'
    wait_reasons = fence_to_copy or map_timing or retry_time or patch == HERE.with_name('ios26-present-wait-reasons550') / 'candidate.patch'
    recompile_issuer = known_image_wb or wait_reasons or presenter_issuer or presenter_operation_wake or single_preflight
    staged_successor = patch == HERE.with_name('ios26-staged-successor473') / 'candidate.patch'
    ordinary_scanout = patch == HERE.with_name('ios26-ordinary-scanout474') / 'candidate.patch'
    vig_geometry = patch == HERE.with_name('ios26-vig-geometry475') / 'candidate.patch'
    qseed_round_trip = patch == HERE.with_name('ios26-qseed-round-trip476') / 'candidate.patch'
    qseed_trace = patch == HERE.with_name('ios26-qseed-first-fault477') / 'candidate.patch'
    qseed_coefficient = patch == HERE.with_name('ios26-qseed-coefficient478') / 'candidate.patch'
    long_dsi = patch == HERE.with_name('ios26-long-dsi479') / 'candidate.patch'
    extended_manual = patch == HERE.with_name('ios26-extended-manual-scanout485') / 'candidate.patch'
    extended_owner = patch == HERE.with_name('ios26-extended-manual-owner502') / 'candidate.patch'
    manual_ordinary_owner = patch == HERE.with_name('ios26-manual-ordinary-owner522') / 'candidate.patch'
    ordinary_tail = patch == HERE.with_name('ios26-ordinary-owner-tail523') / 'candidate.patch'
    long_two_te = patch == HERE.with_name('ios26-two-te-long-owner521') / 'candidate.patch'
    duration_change = long_dsi or extended_manual or extended_owner or long_two_te or ordinary_tail
    logical_scanout = patch in {HERE.with_name(name) / 'candidate.patch' for name in (
        'ios26-logical-scanout480', 'ios26-logical-row-copy481')}
    display_trace_parents = {
        'ios26-logical-partial-seed482': (481, 'ZornScanoutSeconds482.h'),
        'ios26-long-present-gap483': (482, 'ZornLongPresentGap483.h'),
    }
    logical_partial_seed = (patch.parent.name in display_trace_parents and
                            patch == HERE.with_name(patch.parent.name) / 'candidate.patch')
    logical_pairs = patch == HERE.with_name('ios26-logical-pixel-pairs484') / 'candidate.patch'
    optical_markers = patch == HERE.with_name('ios26-optical-present-markers486') / 'candidate.patch'
    optical_pairs = patch == HERE.with_name('ios26-optical-paired-writes487') / 'candidate.patch'
    present_rate = patch == HERE.with_name('ios26-present-rate-overlay488') / 'candidate.patch'
    readable_rate = patch == HERE.with_name('ios26-readable-present-rate489') / 'candidate.patch'
    direct_logical_source = patch == HERE.with_name('ios26-logical-direct-source490') / 'candidate.patch'
    direct_source_successor = patch == HERE.with_name('ios26-direct-source-successor491') / 'candidate.patch'
    deferred_kept_clear = patch == HERE.with_name('ios26-deferred-kept-clear492') / 'candidate.patch'
    manual_link_timing = patch == HERE.with_name('ios26-manual-link-timing493') / 'candidate.patch'
    confirmed_rgb = patch == HERE.with_name('ios26-confirmed-rgb494') / 'candidate.patch'
    optical_rows = patch == HERE.with_name('ios26-contiguous-optical-rows495') / 'candidate.patch'
    replaced_overlay = patch == HERE.with_name('ios26-discard-replaced-overlay496') / 'candidate.patch'
    ordinary_probe_plan = patch == HERE.with_name('ios26-ordinary-probe-plan497') / 'candidate.patch'
    dsi_busy_versions = {
        HERE.with_name('ios26-dsi-busy-timing498') / 'candidate.patch': 497,
        HERE.with_name('ios26-dsi-te-phase499') / 'candidate.patch': 498,
    }
    dsi_busy_timing = patch in dsi_busy_versions
    post_refresh_copies = patch == HERE.with_name('ios26-post-refresh-copies500') / 'candidate.patch'
    producer_budget = patch == HERE.with_name('ios26-ordinary-producer-budget525') / 'candidate.patch'
    ordinary_front = patch == HERE.with_name('ios26-ordinary-front-cadence524') / 'candidate.patch'
    retained_data = patch == HERE.parents[1] / 'storage/ios26-retained-data-ro/candidate.patch'
    manual_end = patch == HERE.with_name('ios26-manual-end572') / 'candidate.patch'
    cadence_trace = manual_end or patch in {HERE.with_name(directory) / 'candidate.patch' for directory in (
        'ios26-manual-cadence570', 'ios26-dedicated-cadence571')}
    serial_tail = patch == HERE.with_name('ios26-display-serial-tail544') / 'candidate.patch'
    first_frame = patch == HERE.with_name('ios26-native-first-frame543') / 'candidate.patch'
    publish_window = patch == HERE.with_name('ios26-native-window-publish542') / 'candidate.patch'
    admission_wake = patch == HERE.with_name('ios26-present-admission-wake541') / 'candidate.patch'
    cadence_sample = patch == HERE.with_name('ios26-cadence-sample-window539') / 'candidate.patch'
    native_scan = patch == HERE.with_name('ios26-native-rgb-scan535') / 'candidate.patch'
    board_owner = patch == HERE.with_name('ios26-board-display-owner534') / 'candidate.patch'
    active_client = patch == HERE.with_name('ios26-active-display-client533') / 'candidate.patch'
    range_insert = patch == HERE.with_name('ios26-vm-range-insert540') / 'candidate.patch'
    audit_cursor = patch == HERE.with_name('ios26-ib-audit-cursor538') / 'candidate.patch'
    table_index = patch == HERE.with_name('ios26-table-page-index537') / 'candidate.patch'
    occupied_surfaces = patch == HERE.with_name('ios26-occupied-surfaces560') / 'candidate.patch'
    indexed_owner = table_index or occupied_surfaces
    owner_prefix = patch == HERE.with_name('ios26-owner-fence-prefix568') / 'candidate.patch'
    queue_prefix = job_release or owner_prefix or patch == HERE.with_name('ios26-completed-queue-prefix551') / 'candidate.patch'
    vm_variant = audit_cursor or range_insert or queue_prefix
    vm_input = 'MiniIOSurface.cpp' if occupied_surfaces else DIRECT_SUBMIT if queue_prefix else TABLE_PAGES if table_index else DIRECT_VM
    surface_cursor = patch == HERE.with_name('ios26-surface-span-cursor532') / 'candidate.patch'
    ordinary_cost = patch == HERE.with_name('ios26-ordinary-present-cost549') / 'candidate.patch'
    render_timing = patch == HERE.with_name('ios26-native-render-timing531') / 'candidate.patch'
    scale_trial = patch == HERE.with_name('ios26-native-filter-comparison530') / 'candidate.patch'
    frame_scan = patch == HERE.with_name('ios26-ordinary-frame-scan555') / 'candidate.patch'
    single_claim = patch == HERE.with_name('ios26-single-row-claim548') / 'candidate.patch'
    packed_bilinear = patch == HERE.with_name('ios26-packed-bilinear558') / 'candidate.patch'
    physical_cache = patch == HERE.with_name('ios26-physical-cache-ranges567') / 'candidate.patch'
    scanout_stores = patch == HERE.with_name('ios26-panel-scanout-stores566') / 'candidate.patch'
    color_lanes = scanout_stores or patch == HERE.with_name('ios26-panel-color-lanes564') / 'candidate.patch'
    panel_filter = color_lanes or patch == HERE.with_name('ios26-panel-horizontal-filter562') / 'candidate.patch'
    flat_pair = panel_filter or patch == HERE.with_name('ios26-native-flat-row-pairs529') / 'candidate.patch' or packed_bilinear
    native_probe = patch == HERE.with_name('ios26-native-probe-window528') / 'candidate.patch'
    native_first = patch == HERE.with_name('ios26-native-front-first527') / 'candidate.patch'
    cadence_owner = patch == HERE.with_name('ios26-ordinary-cadence-owner526') / 'candidate.patch'
    cadence_pair = patch == HERE.with_name('ios26-native-cadence-pair508') / 'candidate.patch'
    restored_serial_shot = patch == HERE.with_name('ios26-restored-serial-shot509') / 'candidate.patch'
    dynamic_two_te = patch == HERE.with_name('ios26-dynamic-two-te510') / 'candidate.patch'
    inherited_te_window = patch == HERE.with_name('ios26-inherited-te-window511') / 'candidate.patch'
    two_te_fault = patch == HERE.with_name('ios26-two-te-fault512') / 'candidate.patch'
    two_te_idle = patch == HERE.with_name('ios26-two-te-idle-confirmation513') / 'candidate.patch'
    two_te_bounded_poll = patch == HERE.with_name('ios26-two-te-bounded-poll515') / 'candidate.patch'
    known_metal_journal = patch == HERE.with_name('ios26-known-metal-journal516') / 'candidate.patch'
    known_metal_budget = patch == HERE.with_name('ios26-known-metal-journal-budget517') / 'candidate.patch'
    two_te_arm_epoch = patch == HERE.with_name('ios26-two-te-arm-epoch520') / 'candidate.patch'
    desktop_material = patch == HERE.with_name('ios26-desktop-material-cdc519') / 'candidate.patch'
    cdc_display_tail = patch == HERE.with_name('ios26-cdc-display-tail507') / 'candidate.patch'
    restore_rows = patch == HERE.with_name('ios26-restore-cached-rows505') / 'candidate.patch'
    ordinary_deadline = patch == HERE.with_name('ios26-ordinary-deadline504') / 'candidate.patch'
    manual_pace_hint = patch == HERE.with_name('ios26-manual-pace-hint503') / 'candidate.patch'
    overlay_cutover = patch == HERE.with_name('ios26-overlay-cutover501') / 'candidate.patch'
    recompile_display = recompile_display or retained_data or known_image_wb or owner_prefix or physical_cache or cdc_display_tail or producer_budget or ordinary_front or cadence_trace or serial_tail or first_frame or publish_window or admission_wake or cadence_sample or native_scan or wait_reasons or single_preflight or board_owner or active_client or vm_variant or indexed_owner or surface_cursor or ordinary_cost or render_timing or scale_trial or frame_scan or single_claim or flat_pair or native_first or native_probe or cadence_owner or cadence_pair or restored_serial_shot or dynamic_two_te or inherited_te_window or two_te_fault or two_te_idle or two_te_bounded_poll or known_metal_journal or known_metal_budget or desktop_material or two_te_arm_epoch or manual_ordinary_owner or ordinary_probe_plan or ordinary_deadline or dsi_busy_timing or post_refresh_copies
    presenter_gap = patch == HERE.with_name('ios26-presenter-gap470') / 'candidate.patch'
    completed_transfer_timing = patch == HERE.with_name('ios26-completed-transfer-timing462') / 'candidate.patch'
    manual_completion_poll = patch == HERE.with_name('ios26-manual-completion-poll463') / 'candidate.patch'
    registry_reasons = patch == HERE.with_name('ios26-registration-reasons454') / 'candidate.patch'
    foreground_error_detail = patch == HERE.with_name('ios26-foreground-error-detail468') / 'candidate.patch'
    registry_wire_parents = {
        HERE.with_name('ios26-registry-deadline457') / 'candidate.patch': 456,
        HERE.with_name('ios26-registry-single-bundle458') / 'candidate.patch': 457,
        HERE.with_name('ios26-registry-dictionary459') / 'candidate.patch': 458,
        HERE.with_name('ios26-registry-container461') / 'candidate.patch': 460,
        HERE.with_name('ios26-foreground-result467') / 'candidate.patch': 466,
        HERE.with_name('ios26-foreground-error-detail468') / 'candidate.patch': 467,
    }
    recompile_registry_wire = registry_reasons or patch in registry_wire_parents
    replace_root_pages = refresh_root_pages or recompile_registry_wire or known_metal_root
    retained_overlay = (retained_data or launch_trace or launch_stages or register_sysctl or replace_root_pages or
                        sampled_scanout or horizontal_filter or presenter_workers or presenter_gap or recompile_issuer or physical_cache or
                        staged_successor or ordinary_scanout or vig_geometry or qseed_round_trip or qseed_trace or qseed_coefficient or
                        duration_change or logical_scanout or logical_partial_seed or logical_pairs or optical_markers or optical_pairs or present_rate or readable_rate or direct_logical_source or direct_source_successor or deferred_kept_clear or manual_link_timing or confirmed_rgb or optical_rows or replaced_overlay or ordinary_probe_plan or dsi_busy_timing or post_refresh_copies or overlay_cutover or manual_pace_hint or ordinary_deadline or restore_rows or cdc_display_tail or producer_budget or ordinary_front or cadence_trace or serial_tail or first_frame or publish_window or admission_wake or cadence_sample or native_scan or wait_reasons or single_preflight or board_owner or active_client or vm_variant or indexed_owner or surface_cursor or ordinary_cost or render_timing or scale_trial or frame_scan or single_claim or flat_pair or native_first or native_probe or cadence_owner or cadence_pair or restored_serial_shot or dynamic_two_te or inherited_te_window or two_te_fault or two_te_idle or two_te_bounded_poll or known_metal_journal or known_metal_budget or desktop_material or two_te_arm_epoch or manual_ordinary_owner or completed_transfer_timing or manual_completion_poll)
    if replace_root_pages != bool(args.root_overlay_receipt):
        parser.error('The selected root overlay requires its verified receipt')
    manual_scene = manual_probe or manual_live
    if manual_scene:
        assert baseline['version'] == 443 and patched_sources == {SCENE} and not args.thermal_probe
        patched_sources.add('ZornK80AutorefreshPeriod347.h')
        patched_sources.add('ZornDpuCommandTransfer339.h' if manual_live else UFS)
    elif foreground:
        assert baseline['version'] == 445 and patched_sources == {SCREEN_SCHEDULE} and not args.thermal_probe
    elif root_overlay:
        assert baseline['version'] == 446 and patched_sources == {ROOT_READER} and not args.thermal_probe
        patched_sources.add(UFS)
        native = baseline['native']
        baseline.update(verify_result=native['verify'], source_binding=native['bindings'], kernel=native['kernel'],
                        link_receipt=native['receipt'], package_manifest=native['manifest'], link_command=native['link_command'])
    elif launch_trace:
        assert baseline['version'] == 447 and patched_sources == {SCENE} and not args.thermal_probe
        patched_sources |= {UFS, EXEC, WRITE}
    elif launch_stages:
        assert baseline['version'] == 448 and patched_sources == {SCENE} and not args.thermal_probe
        patched_sources |= {UFS, EXEC, LAUNCH_HEADER, LAUNCH_STATE}
    elif register_sysctl:
        assert baseline['version'] == 449 and patched_sources == {SCENE} and not args.thermal_probe
        patched_sources.add(SYSCTL)
    elif known_metal_root:
        assert baseline['version'] == 513 and not args.thermal_probe
        patched_sources = {ROOT_PAGES}
    elif refresh_root_pages:
        baseline_version = {
            'ios26-registry-foreground-access466': 465,
            'ios26-registry-container-path465': 464,
            'ios26-registry-container-access464': 462,
            'ios26-registry-after-plan456': 455,
            'ios26-registry-settle455': 454,
            'ios26-screen-probe-registration452': 451,
            'ios26-screen-probe-metadata451': 450,
        }[patch.parent.name]
        assert baseline['version'] == baseline_version
        assert patched_sources == {ROOT_READER} and not args.thermal_probe
        patched_sources = {ROOT_PAGES}
    elif sampled_scanout:
        assert baseline['version'] == 451 and patched_sources == {FRAMEBUFFER} and not args.thermal_probe
        patched_sources.add(UFS)
    elif horizontal_filter:
        assert baseline['version'] == 459 and patched_sources == {FRAMEBUFFER} and not args.thermal_probe
    elif presenter_workers:
        assert baseline['version'] == 468 and patched_sources == {FRAMEBUFFER} and not args.thermal_probe
    elif physical_cache:
        assert baseline['version'] == 566 and patched_sources == {NATIVE_CACHE_CPU} and not args.thermal_probe
    elif known_image_wb:
        assert baseline['version'] == 568 and patched_sources == {HOST_RING} and not args.thermal_probe
        patched_sources.add(UFS)
    elif recompile_issuer:
        expected_version = 564 if job_release else 562 if retirement_delay else 560 if fence_to_copy else 558 if map_timing else 553 if producer_observation else 552 if pending_observation else 551 if retry_time else 549 if wait_reasons else 535 if single_preflight else 471 if presenter_operation_wake else 470
        assert baseline['version'] == expected_version and patched_sources == {HOST_RING} and not args.thermal_probe
        if job_release:
            patched_sources.add(DIRECT_SUBMIT)
        if fence_to_copy:
            patched_sources.add(FRAMEBUFFER)
        if wait_reasons:
            patched_sources.add(UFS)
    elif staged_successor:
        assert baseline['version'] == 472 and patched_sources == {FRAMEBUFFER} and not args.thermal_probe
    elif ordinary_scanout:
        assert baseline['version'] == 473 and patched_sources == {SCENE} and not args.thermal_probe
    elif vig_geometry:
        assert baseline['version'] == 474 and patched_sources == {SCENE} and not args.thermal_probe
        patched_sources.add(UFS)
    elif qseed_round_trip:
        assert baseline['version'] == 475 and patched_sources == {SCENE} and not args.thermal_probe
        patched_sources.add(UFS)
    elif qseed_trace:
        assert baseline['version'] == 476 and patched_sources == {SCENE} and not args.thermal_probe
        patched_sources.add(UFS)
    elif qseed_coefficient:
        assert baseline['version'] == 477 and patched_sources == {SCENE} and not args.thermal_probe
    elif long_dsi:
        assert baseline['version'] == 478 and patched_sources == {SCENE} and not args.thermal_probe
        patched_sources |= {UFS, SUSTAINED}
    elif manual_ordinary_owner:
        assert baseline['version'] == 521 and patched_sources == {SCENE} and not args.thermal_probe
        assert baseline['long_dsi_duration_us'] == 96000000
    elif long_two_te or ordinary_tail:
        assert baseline['version'] == (522 if ordinary_tail else 520) and patched_sources == {SCENE} and not args.thermal_probe
        patched_sources |= {UFS, FRAMEBUFFER, SUSTAINED, 'ZornScanoutSeconds482.h'}
    elif extended_owner:
        assert baseline['version'] == 501 and patched_sources == {UFS} and not args.thermal_probe
        patched_sources |= {SUSTAINED, 'ZornScanoutSeconds482.h'}
    elif extended_manual:
        assert baseline['version'] == 483 and patched_sources == {SCENE} and not args.thermal_probe
        patched_sources |= {UFS, SUSTAINED, 'ZornScanoutSeconds482.h'}
    elif logical_scanout:
        assert baseline['version'] == 479 and patched_sources == {FRAMEBUFFER} and not args.thermal_probe
        patched_sources |= {SCENE, LIVE_SESSION}
    elif logical_partial_seed:
        assert baseline['version'] == display_trace_parents[patch.parent.name][0] and patched_sources == {FRAMEBUFFER} and not args.thermal_probe
        patched_sources.add(UFS)
    elif optical_markers:
        assert baseline['version'] == 485 and patched_sources == {FRAMEBUFFER} and not args.thermal_probe
        patched_sources |= {SCENE, 'ZornLogicalScanout480.h'}
    elif optical_pairs:
        assert baseline['version'] == 486 and patched_sources == {FRAMEBUFFER} and not args.thermal_probe
        patched_sources.add('ZornOpticalPresentMarkers486.h')
    elif present_rate:
        assert baseline['version'] == 487 and patched_sources == {FRAMEBUFFER} and not args.thermal_probe
        patched_sources |= {'ZornOpticalPresentMarkers486.h', 'ZornScanoutSeconds482.h'}
    elif readable_rate:
        assert baseline['version'] == 488 and patched_sources == {FRAMEBUFFER} and not args.thermal_probe
        patched_sources.add('ZornOpticalPresentMarkers486.h')
    elif direct_logical_source:
        assert baseline['version'] == 489 and patched_sources == {FRAMEBUFFER} and not args.thermal_probe
    elif direct_source_successor:
        assert baseline['version'] == 490 and patched_sources == {FRAMEBUFFER} and not args.thermal_probe
    elif deferred_kept_clear:
        assert baseline['version'] == 490 and patched_sources == {FRAMEBUFFER} and not args.thermal_probe
    elif manual_link_timing:
        assert baseline['version'] == 490 and patched_sources == {FRAMEBUFFER} and not args.thermal_probe
        patched_sources |= {SCENE, UFS, SUSTAINED}
    elif confirmed_rgb:
        assert baseline['version'] == 493 and patched_sources == {FRAMEBUFFER} and not args.thermal_probe
    elif optical_rows:
        assert baseline['version'] == 494 and patched_sources == {OPTICAL_HEADER} and not args.thermal_probe
    elif replaced_overlay:
        assert baseline['version'] == 495 and patched_sources == {FRAMEBUFFER} and not args.thermal_probe
    elif ordinary_probe_plan:
        assert baseline['version'] == 496 and patched_sources == {SCENE} and not args.thermal_probe
    elif dsi_busy_timing:
        assert baseline['version'] == dsi_busy_versions[patch] and patched_sources == {SCENE} and not args.thermal_probe
        patched_sources |= {UFS, 'ZornDpuCommandTransfer339.h'}
    elif two_te_arm_epoch:
        assert baseline['version'] == 519 and patched_sources == {TRANSFER} and not args.thermal_probe
        patched_sources.add('ZornScanoutLive348.h')
    elif desktop_material:
        assert baseline['version'] == 515 and patched_sources == {UFS} and not args.thermal_probe
        assert baseline['long_dsi_duration_us'] == 72000000
    elif known_metal_budget:
        assert baseline['version'] == 516 and patched_sources == {UFS} and not args.thermal_probe
        assert baseline['known_Metal_view_sha256'] == '933476094a89d0e373392ec144b48bab1cbe537e3eeef44635d7693873570de5'
    elif known_metal_journal:
        assert baseline['version'] == 514 and patched_sources == {APP_STDERR} and not args.thermal_probe
        assert baseline['known_Metal_view_sha256'] == '933476094a89d0e373392ec144b48bab1cbe537e3eeef44635d7693873570de5'
        patched_sources.add(JOURNAL_CAPTURE)
    elif two_te_bounded_poll:
        assert baseline['version'] in (513, 517) and patched_sources == {SCENE} and not args.thermal_probe
        if baseline['version'] == 517:
            assert baseline['known_Metal_view_sha256'] == '933476094a89d0e373392ec144b48bab1cbe537e3eeef44635d7693873570de5'
        patched_sources.add(TRANSFER)
    elif two_te_idle:
        assert baseline['version'] == 512 and patched_sources == {TRANSFER} and not args.thermal_probe
    elif two_te_fault:
        assert baseline['version'] == 511 and patched_sources == {SCENE} and not args.thermal_probe
        patched_sources.add(UFS)
    elif inherited_te_window:
        assert baseline['version'] == 510 and patched_sources == {SCENE} and not args.thermal_probe
    elif dynamic_two_te:
        assert baseline['version'] == 509 and patched_sources == {SCENE} and not args.thermal_probe
        patched_sources |= {UFS, 'ZornK80AutorefreshPeriod347.h'}
    elif restored_serial_shot:
        assert baseline['version'] == 508 and patched_sources == {FRAMEBUFFER} and not args.thermal_probe
        patched_sources.add(UFS)
    elif producer_budget:
        assert baseline['version'] == 524 and patched_sources == {SCENE} and not args.thermal_probe
        patched_sources.add(FRAMEBUFFER)
    elif ordinary_front:
        assert baseline['version'] == 523 and patched_sources == {SCENE} and not args.thermal_probe
        patched_sources |= {FRAMEBUFFER, UFS, LIVE_SESSION}
    elif retained_data:
        assert baseline['version'] == 571 and patched_sources == {UFS} and not args.thermal_probe
    elif manual_end:
        assert baseline['version'] == 568 and patched_sources == {SCENE} and not args.thermal_probe
        patched_sources |= {UFS, 'ZornUsbCdc26.c', 'ZornPostAutoRefresh479.h'}
    elif cadence_trace:
        assert baseline['version'] == 568 and patched_sources == {SCENE} and not args.thermal_probe
        patched_sources.add(UFS)
    elif serial_tail:
        assert baseline['version'] == 543 and patched_sources == {SCENE} and not args.thermal_probe
        patched_sources.add(UFS)
    elif first_frame:
        assert baseline['version'] == 542 and patched_sources == {SCENE} and not args.thermal_probe
        patched_sources.add(UFS)
    elif publish_window:
        assert baseline['version'] == 541 and patched_sources == {SCENE} and not args.thermal_probe
        patched_sources |= {FRAMEBUFFER, UFS}
    elif admission_wake:
        assert baseline['version'] == 540 and patched_sources == {SCENE} and not args.thermal_probe
        patched_sources.add(FRAMEBUFFER)
    elif cadence_sample:
        assert baseline['version'] == 538 and patched_sources == {SCENE} and not args.thermal_probe
        patched_sources.add('ZornPostAutoRefresh479.h')
    elif native_scan:
        assert baseline['version'] == 534 and patched_sources == {SCENE} and not args.thermal_probe
        patched_sources |= {FRAMEBUFFER, UFS}
    elif board_owner:
        assert baseline['version'] == 533 and patched_sources == {SCENE} and not args.thermal_probe
        patched_sources |= {'ZornGen7DarwinBoardOwner.cpp', 'arc-runtime/ZornDisplayRegisterResources324.inc'}
    elif active_client:
        assert baseline['version'] == 532 and patched_sources == {SCENE} and not args.thermal_probe
        patched_sources |= {FRAMEBUFFER, UFS}
    elif owner_prefix:
        assert baseline['version'] == 566 and patched_sources == {DIRECT_SUBMIT} and not args.thermal_probe
        patched_sources.add(DIRECT_SUBMIT_HEADER)
    elif queue_prefix:
        assert baseline['version'] == 550 and patched_sources == {DIRECT_SUBMIT} and not args.thermal_probe
        patched_sources.add(UFS)
    elif range_insert:
        assert baseline['version'] == 539 and patched_sources == {DIRECT_VM} and not args.thermal_probe
    elif audit_cursor:
        assert baseline['version'] == 537 and patched_sources == {DIRECT_VM} and not args.thermal_probe
    elif occupied_surfaces:
        assert baseline['version'] == 559 and patched_sources == {vm_input} and not args.thermal_probe
    elif table_index:
        assert baseline['version'] == 535 and patched_sources == {TABLE_PAGES} and not args.thermal_probe
    elif surface_cursor:
        assert baseline['version'] == 531 and patched_sources == {DIRECT_VM} and not args.thermal_probe
    elif ordinary_cost:
        assert baseline['version'] == 548 and patched_sources == {UFS} and not args.thermal_probe
    elif render_timing:
        assert baseline['version'] == 528 and patched_sources == {UFS} and not args.thermal_probe
    elif scale_trial:
        assert baseline['version'] == 529 and patched_sources == {SCENE} and not args.thermal_probe
        patched_sources |= {FRAMEBUFFER, UFS}
    elif frame_scan or single_claim:
        assert baseline['version'] == (554 if frame_scan else 544) and patched_sources == {FRAMEBUFFER} and not args.thermal_probe
        patched_sources.add(UFS)
    elif flat_pair:
        assert baseline['version'] == (565 if scanout_stores else 563 if color_lanes else 561 if panel_filter else 555 if packed_bilinear else 528) and patched_sources == {FRAMEBUFFER} and not args.thermal_probe
    elif native_probe:
        assert baseline['version'] == 527 and patched_sources == {SCENE} and not args.thermal_probe
    elif native_first:
        assert baseline['version'] == 526 and patched_sources == {SCENE} and not args.thermal_probe
        patched_sources.add(FRAMEBUFFER)
    elif cadence_owner or cadence_pair:
        assert baseline['version'] == (525 if cadence_owner else 507) and patched_sources == {SCENE} and not args.thermal_probe
        patched_sources |= {UFS, 'ZornPostAutoRefresh479.h'}
    elif cdc_display_tail:
        assert baseline['version'] == 506 and patched_sources == {UFS} and not args.thermal_probe
    elif restore_rows:
        assert baseline['version'] == 504 and patched_sources == {FRAMEBUFFER} and not args.thermal_probe
        patched_sources.add('ZornLogicalScanout480.h')
    elif ordinary_deadline:
        assert baseline['version'] == 502 and patched_sources == {SCENE} and not args.thermal_probe
    elif manual_pace_hint:
        assert baseline['version'] in (502, 505) and patched_sources == {FRAMEBUFFER} and not args.thermal_probe
    elif overlay_cutover:
        assert baseline['version'] == 500 and patched_sources == {FRAMEBUFFER} and not args.thermal_probe
        patched_sources.add(UFS)
    elif post_refresh_copies:
        assert baseline['version'] == 499 and patched_sources == {SCENE} and not args.thermal_probe
        patched_sources |= {UFS, 'ZornPostAutoRefresh479.h'}
    elif logical_pairs:
        assert baseline['version'] == 483 and patched_sources == {FRAMEBUFFER} and not args.thermal_probe
    elif presenter_gap:
        assert baseline['version'] == 468 and patched_sources == {FRAMEBUFFER} and not args.thermal_probe
        patched_sources |= {UFS, 'ZornScaledStageTrace408.h'}
    elif completed_transfer_timing:
        assert baseline['version'] == 461 and patched_sources == {FRAMEBUFFER} and not args.thermal_probe
        patched_sources |= {UFS, 'ZornScaledStageTrace408.h'}
    elif manual_completion_poll:
        assert baseline['version'] == 462 and patched_sources == {SCENE} and not args.thermal_probe
        patched_sources |= {'ZornDpuCommandTransfer339.h', 'ZornK80ManualLive445.h'}
    elif registry_reasons:
        assert baseline['version'] == 453 and patched_sources == {LAUNCH_HEADER} and not args.thermal_probe
        patched_sources.add(LAUNCH_STATE)
    elif patch in registry_wire_parents:
        assert baseline['version'] == registry_wire_parents[patch]
        assert patched_sources == {LAUNCH_HEADER} and not args.thermal_probe
        if foreground_error_detail:
            patched_sources |= {LAUNCH_STATE, LAUNCH_STDERR, UFS}
    elif thermal_guard or cpu_cap:
        assert baseline['version'] == (442 if cpu_cap else 441)
        assert patched_sources == {UFS} and not args.thermal_probe
    else:
        assert baseline['version'] == (439 if recompile_display or args.thermal_probe else 437)
    if args.thermal_probe:
        assert patched_sources == {UFS} and patch == HERE.with_name('ios26-tsens441') / 'candidate.patch'
    patch_stats = subprocess.check_output(['git', 'apply', '--numstat', patch], text=True).splitlines() if not known_metal_root else []
    expected_patch = set() if known_metal_root else patched_sources
    if optical_pairs or readable_rate or manual_link_timing:
        expected_patch = patched_sources - {FRAMEBUFFER}
    elif launcher_entitlements:
        expected_patch = {'opener.entitlements.plist'}
    elif launcher_delta:
        expected_patch = {'OpenScreenProbe.mm'}
    elif refresh_root_pages:
        expected_patch = {'build.py'}
    if {line.split('\t')[-1] for line in patch_stats} != expected_patch or len(patch_stats) != len(expected_patch):
        raise ValueError('Unexpected touched display files')

    def pinned(role):
        record = baseline
        if ((single_preflight or wait_reasons or known_image_wb) and role == 'issuer_dependencies') or ((extended_manual or extended_owner or long_two_te or ordinary_tail) and role == 'board_dependencies') or (
                known_metal_root and role == 'read_overlay'):
            while role not in record:
                previous = record['baseline']
                record = read(exact(Path(previous['path']), previous['sha256']))
        row = record[role]
        return exact(Path(row['path']), row['sha256'])

    verified = read(pinned('verify_result'))
    before = read(pinned('source_binding'))
    parent_receipt = pinned('link_receipt')
    parent_manifest = pinned('package_manifest')
    parent = read(parent_receipt)
    link = read(pinned('link_command'))
    oldtag = baseline['boot_tag']
    assert oldtag == verified['boot_tag'] == before['boot_tag']
    assert before['live_te'] == (0 if foreground or root_overlay or retained_overlay else 2)
    assert verified['package_sha256'] == sha(parent_manifest)
    assert parent['kernel_sha256'] == sha(pinned('kernel'))
    assert parent['inputs_sha256'] == sha(pinned('source_binding'))
    assert parent['cpu_page_bytes'] == 16384 and parent['objects'] == 1400
    source = Path(verified['source'])
    tag = uuid4().hex
    home = pinned('verify_result').parent.parent / f'k80-gpu-{args.label}-{tag}'
    staged, objects = home / 'source', home / 'objects'
    work = home / 'release' / PROFILE / 'zorn_ios26'
    objects.mkdir(parents=True)
    print(home, flush=True)
    subprocess.run(['/bin/cp', '-cR', source, staged], check=True)
    new_sources = {}
    if logical_scanout:
        header = REPO / 'native/display/ZornLogicalScanout480.h'
        target = staged / header.name
        assert not target.exists()
        shutil.copyfile(header, target)
        new_sources[header.name] = dict(path=str(header), sha256=sha(target))
    if logical_partial_seed:
        header = REPO / 'native/display' / display_trace_parents[patch.parent.name][1]
        target = staged / header.name
        assert not target.exists()
        shutil.copyfile(header, target)
        new_sources[header.name] = dict(path=str(header), sha256=sha(target))
    if optical_markers:
        header = REPO / 'native/display/ZornOpticalPresentMarkers486.h'
        target = staged / header.name
        assert not target.exists()
        shutil.copyfile(header, target)
        new_sources[header.name] = dict(path=str(header), sha256=sha(target))
    if long_dsi:
        header = REPO / 'native/display/ZornPostAutoRefresh479.h'
        target = staged / header.name
        assert not target.exists()
        shutil.copyfile(header, target)
        new_sources[header.name] = dict(path=str(header), sha256=sha(target))
    if vig_geometry:
        geometry = REPO / 'native/display' / VIG_GEOMETRY
        target = staged / VIG_GEOMETRY
        assert not target.exists()
        shutil.copyfile(geometry, target)
        new_sources[VIG_GEOMETRY] = dict(path=str(geometry), sha256=sha(target))
    if qseed_round_trip:
        exact(staged / VIG_GEOMETRY, sha(pinned('vig_source')))
        for name in ('ZornQseedScanout.h', 'ZornQseedRoundTrip.h'):
            header = REPO / 'native/display' / name
            target = staged / name
            assert not target.exists()
            shutil.copyfile(header, target)
            new_sources[name] = dict(path=str(header), sha256=sha(target))
    if qseed_trace:
        for name, role in (('ZornQseedScanout.h', 'qseed_configuration'),
                           ('ZornQseedRoundTrip.h', 'qseed_transaction')):
            exact(staged / name, sha(pinned(role)))
        header = REPO / 'native/display/ZornQseedTrace477.h'
        target = staged / header.name
        assert not target.exists()
        shutil.copyfile(header, target)
        new_sources[header.name] = dict(path=str(header), sha256=sha(target))
    if qseed_coefficient:
        for role in ('qseed_configuration', 'qseed_transaction', 'qseed_trace_source'):
            source_header = pinned(role)
            exact(staged / source_header.name, sha(source_header))
    patched_origins = {}
    sysctl_overlay_source = None
    if root_overlay or retained_overlay:
        root_object, = (Path(path) for path in parent['link_objects'] if Path(path).stem.endswith('-ZornHfsRoot26'))
        native_root, = {Path(word) for word in root_object.with_suffix('.d').read_text().split()
                        if Path(word).name == ROOT_READER}
        native_window = native_root.with_name(ROOT_WINDOW)
        if known_metal_root or known_image_wb or wait_reasons or single_preflight:
            native_window, = {Path(word) for word in root_object.with_suffix('.d').read_text().split()
                              if Path(word).name == ROOT_WINDOW}
            previous_deps = read(pinned('root_dependencies'))
            root_args = read(root_object.with_name(root_object.name + '.command.json'))['arguments']
            vfs = read(Path(root_args[root_args.index('-ivfsoverlay') + 1]))
            window_alias, = (Path(row['external-contents']) for row in vfs['roots']
                             if row['type'] == 'file' and row['name'] == str(native_window))
            assert window_alias == source / ROOT_WINDOW
            exact(window_alias, previous_deps[str(native_window)])
    if root_overlay:
        patched_origins[ROOT_READER] = exact(native_root, '2eaf9419da077be47995c4dd9312abeb224f118af0526b383fb7c2cb25ebfb62')
        exact(source / ROOT_WINDOW, 'c31d5e10f6289dff1c63492a51fa68a135b9c0a0684d60363b26861329fc4e74')
        shutil.copyfile(native_root, staged / ROOT_READER)
        overlay_header = patch.with_name('ZornRootReadOverlay447.h')
        shutil.copyfile(overlay_header, staged / overlay_header.name)
        new_sources[overlay_header.name] = dict(path=str(overlay_header), sha256=sha(overlay_header))
        packed = baseline['root']['read_overlay_receipt']
        generator = patch.with_name('generate-read-pages.py')
        pages = staged / ROOT_PAGES
        runpy.run_path(str(generator))['generate'](packed['path'], packed['sha256'],
                                                   staged / ROOT_WINDOW, pages)
        new_sources[pages.name] = dict(path=str(pages), sha256=sha(pages), generator=sha(generator),
                                       verified_receipt_sha256=packed['sha256'])
    if launch_trace:
        for role in ('native_root_source', 'root_window', 'native_overlay_pages'):
            previous = pinned(role)
            assert previous == source / previous.name
            exact(staged / previous.name, sha(previous))
        for name, digest in {EXEC:'dc6ef5e28d40baa0e3d8950dad98b0ae85735846ba865a58091e6e2cced8bff7',
                             WRITE:'ef6a68da80931bca1c6448bd97b4a2d78631a592f111a45d518b94d34bbd192f'}.items():
            owner, = (Path(path) for path in parent['link_objects']
                      if Path(path).stem.endswith('-' + Path(name).stem))
            native, = {Path(path) for path in owner.with_suffix('.d').read_text().split() if Path(path).name == name}
            patched_origins[name] = exact(native, digest)
            shutil.copyfile(native, staged / name)
        for name in (LAUNCH_HEADER, LAUNCH_STATE, LAUNCH_STDERR):
            own_source = patch.with_name(name)
            shutil.copyfile(own_source, staged / name)
            new_sources[name] = dict(path=str(own_source), sha256=sha(own_source))
    if (launch_stages or register_sysctl or replace_root_pages or sampled_scanout or horizontal_filter or
            presenter_workers or presenter_gap or recompile_issuer or staged_successor or completed_transfer_timing or manual_completion_poll):
        for role in ('native_root_source', 'root_window', 'native_overlay_pages'):
            if (known_metal_root or known_image_wb or wait_reasons or single_preflight) and role == 'root_window':
                previous = window_alias
            else:
                previous = pinned(role)
                assert previous == source / previous.name
            exact(staged / previous.name, sha(previous))
    if replace_root_pages:
        receipt_path = args.root_overlay_receipt.resolve()
        receipt = read(receipt_path)
        old_receipt = read(pinned('read_overlay'))
        assert receipt['donor'] == old_receipt['donor']
        assert receipt['candidate']['sha256'] != old_receipt['candidate']['sha256']
        if known_metal_root:
            assert receipt['changed_pages'] == 40 and receipt['candidate']['sha256'] == (
                '933476094a89d0e373392ec144b48bab1cbe537e3eeef44635d7693873570de5')
        generator = HERE.with_name('ios26-screen-probe-ram-root447') / 'generate-read-pages.py'
        pages = staged / ROOT_PAGES
        pages.unlink()
        runpy.run_path(str(generator))['generate'](receipt_path, sha(receipt_path), staged / ROOT_WINDOW, pages)
        new_sources[ROOT_PAGES] = dict(path=str(pages), sha256=sha(pages), generator=sha(generator),
                                       verified_receipt_sha256=sha(receipt_path))
    if launch_stages:
        exact(staged / EXEC, before['changed_sources'][EXEC]['after'])
        for name in (LAUNCH_HEADER, LAUNCH_STATE, LAUNCH_STDERR):
            exact(staged / name, before['added_sources'][name]['sha256'])
    if register_sysctl:
        owner, = (Path(path) for path in parent['link_objects'] if Path(path).stem.endswith('-kern_newsysctl'))
        native, = {Path(word) for word in owner.with_suffix('.d').read_text().split() if Path(word).name == SYSCTL}
        native_recipe = read(owner.with_name(owner.name + '.command.json'))
        native_args = native_recipe['arguments']
        overlays = read(Path(native_args[native_args.index('-ivfsoverlay') + 1]))
        row, = (row for row in overlays['roots'] if row['type'] == 'file' and row['name'] == str(native))
        sysctl_overlay_source = exact(Path(row['external-contents']),
                                      '5bc025817df9ca83b6a11e2e71f9ae0aaf262a908350f6664408fbd29fb8ef05')
        patched_origins[SYSCTL] = native
        shutil.copyfile(sysctl_overlay_source, staged / SYSCTL)
    if args.thermal_probe:
        upstream = project/'UniXNU-houji/kernel/overlay/iokit/Kernel/arm/HoujiThermalPolicy.h'
        exact(upstream, 'e91a028c3796aaf7db82d5273c26521cbf781087d45e77cf671322aa7a1e73b6')
        for vendor_source in (upstream, patch.with_name('ZornTsens441.h')):
            target = staged/vendor_source.name
            assert not target.exists()
            shutil.copyfile(vendor_source, target)
            new_sources[target.name] = dict(path=str(vendor_source), sha256=sha(target))
    if thermal_guard:
        for name in ('ZornTsens441.h', 'HoujiThermalPolicy.h'):
            exact(staged/name, before['added_sources'][name]['sha256'])
        guard = patch.with_name('ZornTsensGuard442.h')
        target = staged/guard.name
        assert not target.exists()
        shutil.copyfile(guard, target)
        new_sources[guard.name] = dict(path=str(guard), sha256=sha(target))
    if cpu_cap:
        exact(staged/'ZornTsensGuard442.h', before['added_sources']['ZornTsensGuard442.h']['sha256'])
        ep = patch.with_name('ZornEpssCap443.h')
        target = staged/ep.name
        assert not target.exists()
        shutil.copyfile(ep, target)
        new_sources[ep.name] = dict(path=str(ep), sha256=sha(target))
    if manual_scene:
        exact(staged/'ZornEpssCap443.h', before['added_sources']['ZornEpssCap443.h']['sha256'])
        manual = patch.with_name('ZornK80ManualLive445.h' if manual_live else 'ZornK80ManualProbe444.h')
        target = staged/manual.name
        assert not target.exists()
        shutil.copyfile(manual, target)
        new_sources[manual.name] = dict(path=str(manual), sha256=sha(target))
    identities = set(prior['IDENTITIES'])
    changed = {UFS, 'ZornUsbCdc26.c', *(f'record-identity/{name}' for name in identities)}
    for name in sorted(changed):
        exact(source / name, before['changed_sources'][name]['after'])
    parent_scene = Path(before['live_te_compile_recipe'].removesuffix('.command.json'))
    refresh_recipe = Path(before['refresh_compile_recipe'])
    parent_display = Path(str(refresh_recipe).removesuffix('.command.json'))
    if ordinary_scanout:
        present_trace, = {Path(word) for word in parent_display.with_suffix('.d').read_text().split()
                          if Path(word).name == 'ZornPresentTrace245.h'}
        exact(staged / present_trace.name, sha(present_trace))
    host_ring = None
    if recompile_issuer:
        host_ring, = (Path(path) for path in parent['link_objects'] if Path(path).stem.endswith('-' + Path(HOST_RING).stem))
    board_sources = {}
    if board_owner:
        board_object, = (Path(path) for path in parent['link_objects']
                         if Path(path).stem.endswith('-ZornGen7DarwinBoardOwner'))
        for name in patched_sources - {SCENE}:
            original, = {Path(word) for word in board_object.with_suffix('.d').read_text().split()
                         if Path(word).name == Path(name).name}
            board_sources[original] = staged / name
            exact(staged / name, sha(original))
            patched_origins[name] = original
    def effective_files(arguments):
        files = {}
        for i, option in enumerate(arguments[:-1]):
            if option == '-ivfsoverlay':
                for row in read(Path(arguments[i+1]))['roots']:
                    assert row['type'] == 'file'
                    files[Path(row['name'])] = Path(row['external-contents'])
        return files

    vm_object = None
    if surface_cursor or indexed_owner or vm_variant:
        vm_object, = (Path(path) for path in parent['link_objects']
                      if Path(path).stem.endswith('-' + Path(vm_input).stem))
        vm_source, = {Path(word) for word in vm_object.with_suffix('.d').read_text().split()
                      if Path(word).name == Path(vm_input).name}
        if table_index:
            assert not (staged / vm_input).exists()
            shutil.copyfile(vm_source, staged / vm_input)
        vm_parent_source = vm_source
        if vm_variant:
            parent_args = read(Path(str(vm_object) + '.command.json'))['arguments']
            vm_parent_source = effective_files(parent_args).get(vm_source, vm_source)
            if not queue_prefix:
                exact(vm_parent_source, sha(pinned('vm_source')))
        exact(staged / vm_input, sha(vm_parent_source))
        patched_origins[vm_input] = vm_parent_source
    if physical_cache:
        native_cache_review = read(REPO / 'docs/evidence/k80-gpu-v567-physical-cache-link-2026-11-22.json')
        assert native_cache_review['parent_kernel_sha256'] == parent['kernel_sha256']
        assert native_cache_review['patch_sha256'] == sha(patch)
        cache_object_input = native_cache_review['prior_object']
        cache_object = exact(Path(cache_object_input['path']), cache_object_input['sha256'])
        assert parent['link_objects'][str(cache_object)] == cache_object_input['sha256']
        recipe_pin = native_cache_review['recipe']
        cache_recipe = exact(Path(recipe_pin['path']), recipe_pin['sha256'])
        recipe = json.loads(cache_recipe.read_text().strip().rstrip(','))
        cache_source_pin = native_cache_review['source']
        cache_source = exact(Path(cache_source_pin['path']), cache_source_pin['sha256'])
        assert Path(recipe['file']) == cache_source
        patched_origins[NATIVE_CACHE_CPU] = cache_source
        shutil.copyfile(cache_source, staged / NATIVE_CACHE_CPU)
    submit_header_origins = {}
    if owner_prefix:
        for name in parent['link_objects']:
            object_path = Path(name)
            dependency_path = object_path.with_suffix('.d')
            if not dependency_path.is_file():
                continue
            headers = {Path(word) for word in dependency_path.read_text().split()
                       if Path(word).name == Path(DIRECT_SUBMIT_HEADER).name}
            if headers:
                header, = headers
                submit_header_origins[object_path] = exact(header, sha(source / DIRECT_SUBMIT_HEADER))
        assert len(submit_header_origins) == 6 and vm_object in submit_header_origins
        patched_origins[DIRECT_SUBMIT_HEADER] = source / DIRECT_SUBMIT_HEADER
        exact(staged / DIRECT_SUBMIT_HEADER, sha(source / DIRECT_SUBMIT_HEADER))
    display_source = None
    for name in patched_sources - {UFS, ROOT_PAGES, "ZornUsbCdc26.c"} - ({EXEC} if launch_stages else set()) - patched_origins.keys():
        prior_object = host_ring if name == HOST_RING else parent_display if recompile_display else parent_scene
        if (extended_manual or extended_owner or long_two_te or ordinary_tail) and name in ("ZornScanoutSeconds482.h", FRAMEBUFFER):
            prior_object = parent_display
        if (producer_budget or ordinary_front or logical_scanout or optical_markers or manual_link_timing or ordinary_probe_plan or ordinary_deadline) and name in (SCENE, LIVE_SESSION):
            prior_object = parent_scene
        if (dynamic_two_te or inherited_te_window or two_te_fault) and name in (SCENE, 'ZornK80AutorefreshPeriod347.h'):
            prior_object = parent_scene
        if (long_two_te or ordinary_tail) and name in (SCENE, SUSTAINED):
            prior_object = parent_scene
        if ((two_te_idle or two_te_bounded_poll) and name in (SCENE, TRANSFER)) or two_te_arm_epoch or manual_ordinary_owner:
            prior_object = parent_scene
        if dsi_busy_timing and name in (SCENE, 'ZornDpuCommandTransfer339.h'):
            prior_object = parent_scene
        if (post_refresh_copies or producer_budget or ordinary_front or cadence_trace or serial_tail or first_frame or publish_window or admission_wake or cadence_sample or native_scan or wait_reasons or single_preflight or board_owner or active_client or vm_variant or indexed_owner or surface_cursor or ordinary_cost or render_timing or scale_trial or frame_scan or single_claim or flat_pair or native_first or native_probe or cadence_owner or cadence_pair or restored_serial_shot or dynamic_two_te or inherited_te_window or two_te_fault or two_te_idle or two_te_bounded_poll or known_metal_journal) and name in (SCENE, 'ZornPostAutoRefresh479.h'):
            prior_object = parent_scene
        if (foreground_error_detail and name == LAUNCH_STDERR) or (
                known_metal_journal and name in (APP_STDERR, JOURNAL_CAPTURE)):
            prior_object, = (Path(path) for path in parent['link_objects']
                             if Path(path).stem.endswith('-' + Path(WRITE).stem))
        if fence_to_copy and name == FRAMEBUFFER:
            prior_object = parent_display
        original, = {Path(word) for word in prior_object.with_suffix('.d').read_text().split()
                     if Path(word).name == name}
        original_digest = (read(pinned('issuer_dependencies'))[str(original)]
                           if name == HOST_RING and (wait_reasons or presenter_operation_wake or single_preflight or known_image_wb) else sha(original))
        if fence_to_copy and name == FRAMEBUFFER:
            original_digest = sha(pinned('framebuffer_source'))
        exact(staged / name, original_digest)
        if known_metal_journal and name in (APP_STDERR, JOURNAL_CAPTURE):
            patched_origins[name] = original
        if recompile_display and name == FRAMEBUFFER:
            display_source = original.parent
        if name == HOST_RING:
            issuer_source = original
    changed |= patched_sources
    if recompile_registry_wire:
        changed.add(ROOT_PAGES)
    if not refresh_root_pages and not known_metal_root:
        subprocess.run(['git', 'apply', '--whitespace=error', patch], cwd=staged, check=True)
    for name in identities:
        prior['replace'](staged / 'record-identity' / name, prior['wire'](oldtag), prior['wire'](tag), 1)
    prior['replace'](staged / 'ZornUsbCdc26.c', oldtag[:12].upper(), tag[:12].upper(), 1)
    prior['replace'](staged / 'ZornUfsOwner26.cpp', oldtag, tag, 2)
    if retained_data:
        core, = (Path(p) for p in parent['link_objects'] if p.endswith('-ZornUfsCore26.cpo'))
        recipe_path = Path(str(core) + '.command.json')
        recipe = read(recipe_path)
        origin, = (Path(a) for a in recipe['arguments'] if a.endswith('/ZornUfsCore26.cpp'))
        exact(origin, '04f072939955819edc8dddd8c902a72c2876998d71aa5efe839f92a3f7e1ed7e')
        core_source = staged / origin.name
        exact(core_source, sha(origin))
        extra = set()
        for name in ('ZornRetainedData26.h', 'ZornRetainedDataUfs26.inc'):
            target = staged / name
            assert not target.exists()
            component = patch.with_name(name)
            shutil.copyfile(component, target)
            new_sources[name] = dict(path=str(component), sha256=sha(target))
            extra.add(target)
        prior['replace'](core_source, 'namespace ZornUfsCore26 {',
                         '#include "ZornRetainedData26.h"\n\nnamespace ZornUfsCore26 {', 1)
        prior['replace'](core_source, '#include "ZornPlatformRecordIo26.inc"',
                         '#include "ZornPlatformRecordIo26.inc"\n#include "ZornRetainedDataUfs26.inc"', 1)
        changed.add(origin.name)
        patched_origins[origin.name] = origin

    ledger = {Path(name): digest for name, digest in parent['link_objects'].items()}
    assert len(ledger) == 1400
    wanted = {Path(name).name for name in changed}
    dependencies = {}
    for path, digest in ledger.items():
        exact(path, digest)
        dep = path.with_suffix('.d')
        if dep.is_file():
            matches = {Path(word).name for word in dep.read_text().split()} & wanted
            if matches:
                dependencies[path] = matches
    expected_objects = EXPECTED_OBJECTS | ({DISPLAY} if recompile_display or duration_change else set())
    if panel_filter:
        filter_test = HERE.with_name('ios26-panel-horizontal-filter562') / 'check.py'
        subprocess.run([sys.executable, '-B', filter_test, staged,
                        home/'host-tests/panel-filter'], check=True)
    if admission_wake:
        subprocess.run([sys.executable, '-B', patch.with_name('check.py'), source, staged,
                        home / 'host-tests/admission'], check=True)
    if owner_prefix:
        expected_objects.update(path.stem.split('-',1)[1] for path in submit_header_origins)
    if board_owner:
        expected_objects.add('ZornGen7DarwinBoardOwner')
    if surface_cursor or indexed_owner or vm_variant:
        expected_objects.add(vm_object.stem.split('-', 1)[1])
        if queue_prefix:
            queue_test = patch.with_name('check-chain.py') if job_release else patch.with_name('check.py')
            subprocess.run([sys.executable, '-B', queue_test, source.parent, staged,
                            home / 'host-tests/queue-prefix'], check=True)
        elif vm_variant:
            subprocess.run([sys.executable, '-B', patch.with_name('check.py'), source, staged,
                            home / ('host-tests/range-insert' if range_insert else 'host-tests/ib-audit-cursor')], check=True)
        if occupied_surfaces:
            subprocess.run([sys.executable, '-B', HERE.parents[2] / 'scripts/check-ios26-surface-association.py',
                            '--source-root', staged, '--out', home / 'host-tests/surface-association'], check=True)
        if table_index:
            subprocess.run([sys.executable, '-B', patch.with_name('check.py'), staged,
                            home / 'host-tests/table-page-index'], check=True)
    if duration_change or manual_link_timing:
        expected_objects.add('ZornGen7DarwinBoardOwner')
    if launch_trace or launch_stages or recompile_registry_wire:
        expected_objects |= {Path(EXEC).stem, Path(WRITE).stem}
    if known_metal_journal:
        expected_objects.add(Path(WRITE).stem)
    if register_sysctl:
        expected_objects.add(Path(SYSCTL).stem)
    if recompile_issuer:
        expected_objects.add(Path(HOST_RING).stem)
        (home/'host-tests').mkdir(exist_ok=True)
        test_dir = home/'host-tests/presenter-issuer'
        inputs = ([staged, test_dir, source.parent] if known_image_wb else
                  [staged, test_dir, staged] if fence_to_copy else [source.parent, staged, test_dir])
        subprocess.run([sys.executable, '-B', patch.with_name('check.py'), *inputs], check=True)
    if staged_successor:
        (home/'host-tests').mkdir()
        subprocess.run([sys.executable, '-B', str(patch.with_name('check.py')), str(staged),
                        str(home/'host-tests/staged-queue')], check=True)
    assert len(dependencies) == len(expected_objects)
    assert {path.stem.split('-', 1)[1] for path in dependencies} == expected_objects

    def compile_inputs(path, cwd):
        words = path.with_suffix('.d').read_text().partition(':')[2].split()
        return {(Path(cwd) / word).resolve() for word in words if word != chr(92)}

    def compile_object(path):
        object_name = path.stem.split('-', 1)[1]
        retained_bsd = None
        retained_write = known_metal_journal and object_name + '.c' == WRITE
        if retained_write or (recompile_registry_wire and object_name + '.c' in (EXEC, WRITE)):
            prior_header, = {Path(word) for word in path.with_suffix('.d').read_text().split()
                             if Path(word).name == LAUNCH_HEADER}
            exact(prior_header, sha(source / LAUNCH_HEADER))
            retained_bsd = prior_header.parent
            exact(retained_bsd / (object_name + '.c'), sha(source / (object_name + '.c')))

        def relocate(text):
            text = text.replace(str(source), str(staged))
            if retained_bsd is not None:
                text = text.replace(str(retained_bsd), str(staged))
            if path == parent_display and display_source is not None:
                text = text.replace(str(display_source), str(staged))
            return text

        original = path.with_name(path.name + '.command.json')
        recipe = read(original)
        args = [relocate(arg) for arg in recipe['arguments']]
        if manual_live and path == parent_scene:
            assert args.count('-DZORN_SCANOUT_TEST_TE=2') == 1
            args[args.index('-DZORN_SCANOUT_TEST_TE=2')] = '-DZORN_SCANOUT_TEST_TE=0'
        if root_overlay and path == root_object:
            args[1:1] = ['-I', str(staged)]
        bsd_trace = launch_trace and object_name + '.c' in (EXEC, WRITE)
        if bsd_trace:
            args[1:1] = ['-idirafter', str(staged)]
        target = objects / path.name
        release.new_output_paths(args, target)
        aliases = {}
        for index, flag in enumerate(args[:-1]):
            if flag == '-ivfsoverlay':
                overlay = objects / f'{path.name}.{index}.vfs.json'
                overlay_text = relocate(Path(args[index + 1]).read_text())
                if root_overlay and path == root_object:
                    data = json.loads(overlay_text)
                    for native_path in (native_root, native_window):
                        assert all(row['name'] != str(native_path) for row in data['roots'])
                        data['roots'].append({'type':'file', 'name':str(native_path),
                                              'external-contents':str(staged / native_path.name)})
                    write(overlay, data)
                elif bsd_trace:
                    data = json.loads(overlay_text)
                    native_path = patched_origins[object_name + '.c']
                    assert all(row['name'] != str(native_path) for row in data['roots'])
                    data['roots'].append({'type':'file', 'name':str(native_path),
                                          'external-contents':str(staged / native_path.name)})
                    write(overlay, data)
                elif retained_write:
                    data = json.loads(overlay_text)
                    for name in (APP_STDERR, JOURNAL_CAPTURE):
                        native_path = str(patched_origins[name])
                        assert all(row['name'] != native_path for row in data['roots'])
                        data['roots'].append({'type':'file', 'name':native_path,
                                              'external-contents':str(staged / name)})
                    write(overlay, data)
                elif register_sysctl and object_name == Path(SYSCTL).stem:
                    data = json.loads(overlay_text)
                    native_path = patched_origins[SYSCTL]
                    row, = (row for row in data['roots'] if row['name'] == str(native_path))
                    assert row['type'] == 'file' and row['external-contents'] == str(sysctl_overlay_source)
                    row['external-contents'] = str(staged / SYSCTL)
                    write(overlay, data)
                else:
                    overlay.write_text(overlay_text)
                args[index + 1] = str(overlay)
                aliases.update({row['name']: row['external-contents'] for row in read(overlay)['roots']
                                if row['type'] == 'file' and Path(row['name']).name
                                in identities | patched_origins.keys() | {ROOT_WINDOW, ROOT_READER, EXEC, WRITE, HOST_RING}})
        if board_owner and path == board_object:
            overlay = objects / 'active-display-board.vfs.json'
            write(overlay, {'version': 0, 'use-external-names': False, 'roots': [
                {'type': 'file', 'name': str(origin), 'external-contents': str(dest)}
                for origin, dest in board_sources.items()]})
            args.extend(['-ivfsoverlay', str(overlay)])
        if path == vm_object:
            assert args.count(str(vm_source)) == 1
            overlay = objects / 'surface-span-cursor.vfs.json'
            write(overlay, {'version': 0, 'use-external-names': False, 'roots': [
                {'type': 'file', 'name': str(vm_source), 'external-contents': str(staged / vm_input)}]})
            args.extend(['-ivfsoverlay', str(overlay)])
        if path in submit_header_origins:
            header_origin = Path(relocate(str(submit_header_origins[path])))
            assert str(header_origin) not in aliases
            overlay = objects / f'{path.name}.submit-header.vfs.json'
            write(overlay, {'version': 0, 'use-external-names': False, 'roots': [
                {'type': 'file', 'name': str(header_origin),
                 'external-contents': str(staged / DIRECT_SUBMIT_HEADER)}]})
            args.extend(['-ivfsoverlay', str(overlay)])
        if path == host_ring:
            assert str(issuer_source) in args
            if presenter_operation_wake:
                assert aliases[str(issuer_source)] == str(staged / HOST_RING)
            else:
                overlay = objects / 'presenter-issuer-source.vfs.json'
                write(overlay, {'version': 0, 'use-external-names': False,
                                'roots': [{'type': 'file', 'name': str(issuer_source),
                                           'external-contents': str(staged / HOST_RING)}]})
                args.extend(['-ivfsoverlay', str(overlay)])
        sustained_dep = None
        if (duration_change or manual_link_timing) and SUSTAINED in dependencies[path]:
            original_header, = {Path(word) for word in path.with_suffix('.d').read_text().split()
                                if Path(word).name == SUSTAINED}
            if (extended_manual or extended_owner or long_two_te or ordinary_tail or manual_link_timing) and original_header != source / SUSTAINED:
                # The board recipe from v479 names the original VFS alias.
                parent_board = read(pinned('board_dependencies'))
                assert parent_board[str(original_header)] == sha(source / SUSTAINED)
            else:
                exact(original_header, sha(source / SUSTAINED))
            sustained_dep = Path(relocate(str(original_header))).resolve()
            if sustained_dep != staged / SUSTAINED:
                overlay = objects / f'{target.name}.sustained.vfs.json'
                write(overlay, {'version': 0, 'use-external-names': False, 'roots': [
                    {'type': 'file', 'name': str(sustained_dep), 'external-contents': str(staged / SUSTAINED)}]})
                args.extend(['-ivfsoverlay', str(overlay)])
                aliases[str(sustained_dep)] = str(staged / SUSTAINED)
        expected_refresh = [REFRESH_ARG] if path.stem.endswith('-' + DISPLAY) else []
        assert [arg for arg in args if arg.startswith('-DZORN_IOS26_FB_DEFAULT_HZ=')] == expected_refresh
        cwd = relocate(recipe['cwd'])
        write(target.with_name(target.name + '.command.json'),
              dict(arguments=args, cwd=cwd, prior_recipe=str(original), prior_recipe_sha256=sha(original)))
        release.checked(args, cwd=cwd, log=target.with_suffix('.log'))
        resolved = {Path(token) for token in target.with_suffix('.d').read_text().split()}
        for name in dependencies[path] - identities:
            if launch_stages and name == EXEC:
                assert {aliases[str(dep)] for dep in resolved if dep.name == EXEC} == {str(staged / EXEC)}
            else:
                expected = issuer_source if name == HOST_RING else patched_origins.get(name, staged / name)
                if retained_data and path == core and name == core_source.name:
                    expected = core_source
                if board_owner and path == board_object:
                    expected, = (origin for origin in board_sources if origin.name == name)
                if path in submit_header_origins and name == Path(DIRECT_SUBMIT_HEADER).name:
                    expected = header_origin
                    prior_files = effective_files(recipe['arguments'])
                    new_files = effective_files(args)
                    assert prior_files.get(submit_header_origins[path], submit_header_origins[path]) == submit_header_origins[path]
                    assert new_files[header_origin] == staged / DIRECT_SUBMIT_HEADER
                    assert compile_inputs(target, cwd) == {
                        Path(relocate(str(dep))).resolve() for dep in compile_inputs(path, recipe['cwd'])}
                if path == vm_object and name == Path(vm_input).name:
                    expected = vm_source
                    assert compile_inputs(target, cwd) == compile_inputs(path, recipe['cwd'])
                    if indexed_owner or vm_variant:
                        prior_files = effective_files(recipe['arguments'])
                        new_files = effective_files(args)
                        inputs = {}
                        for dep in compile_inputs(target, cwd):
                            old_file = prior_files.get(dep, dep)
                            new_file = new_files.get(dep, dep)
                            if dep == vm_source:
                                assert old_file == vm_parent_source and new_file == staged / vm_input
                            elif owner_prefix and dep == header_origin:
                                assert new_file == staged / DIRECT_SUBMIT_HEADER
                            else:
                                exact(new_file, sha(old_file))
                            inputs[str(dep)] = sha(new_file)
                        write(home / ('surface-dependencies.json' if occupied_surfaces else 'submit-dependencies.json' if queue_prefix else 'vm-dependencies.json' if vm_variant else 'table-dependencies.json'), inputs)
                if retained_write and name in (APP_STDERR, JOURNAL_CAPTURE):
                    assert aliases[str(expected)] == str(staged / name)
                if (duration_change or manual_link_timing) and name == SUSTAINED:
                    expected = sustained_dep
                assert expected in resolved, (name, path)
        if path == host_ring:
            originals = {Path(relocate(str(dep))).resolve(): dep for dep in compile_inputs(path, recipe['cwd'])}
            actual = compile_inputs(target, cwd)
            added = actual - originals.keys()
            if known_image_wb:
                assert sorted(str(dep).split('/EXPORT_HDRS/osfmk/')[-1] for dep in added) == [
                    'arm/memory_types.h', 'machine/config.h', 'machine/memory_types.h', 'vm/memory_types.h']
            else:
                assert not added
            assert actual == originals.keys() | added and issuer_source in actual, (actual - originals.keys(), originals.keys() - actual)
            previous_files = effective_files(recipe['arguments'])
            current_files = effective_files(args)
            verified_inputs = {}
            for dep in sorted(actual):
                parent_file = previous_files.get(originals.get(dep, dep), originals.get(dep, dep))
                used = current_files.get(dep, dep)
                if dep == issuer_source:
                    assert used == staged / HOST_RING
                    exact(parent_file, sha(source / HOST_RING))
                else:
                    exact(used, sha(parent_file))
                verified_inputs[str(dep)] = sha(used)
            write(home/'issuer-dependencies.json', verified_inputs)
        generated_consumer = (path == root_object if root_overlay else
                              path.stem.endswith('-' + (SCENE.removesuffix('.cpp') if manual_scene else UFS.removesuffix('.cpp'))))
        if generated_consumer and not (retained_data or launch_trace or replace_root_pages or logical_scanout or logical_partial_seed or optical_markers):
            for name in new_sources:
                assert staged / name in resolved
        if launch_trace:
            trace_files = {Path(SCENE).stem: {LAUNCH_HEADER, LAUNCH_STATE}, Path(UFS).stem: {LAUNCH_HEADER},
                           Path(EXEC).stem: {LAUNCH_HEADER}, Path(WRITE).stem: {LAUNCH_HEADER, LAUNCH_STDERR}}
            assert resolved & {staged / name for name in new_sources} == {
                staged / name for name in trace_files.get(object_name, ())}
            if bsd_trace:
                assert aliases[str(native_path)] == str(staged / native_path.name)
                expected = {Path(relocate(str(dep))) for dep in compile_inputs(path, recipe['cwd'])}
                expected |= {staged / name for name in trace_files[object_name]}
                actual = compile_inputs(target, cwd)
                assert expected == actual, (actual - expected, expected - actual)
                write(home / (object_name + '-dependencies.json'),
                      {str(dep): sha(Path(aliases.get(str(dep), dep))) for dep in sorted(actual)})
        if retained_write or ((launch_stages or recompile_registry_wire) and object_name + '.c' in (EXEC, WRITE)) or (
                register_sysctl and object_name + '.c' == SYSCTL):
            actual = compile_inputs(target, cwd)
            expected = {Path(relocate(str(dep))) for dep in compile_inputs(path, recipe['cwd'])}
            assert actual == expected, (actual - expected, expected - actual)
            native_path, = {dep for dep in actual if dep.name == object_name + '.c'}
            assert aliases[str(native_path)] == str(staged / native_path.name)
            write(home / (object_name + '-dependencies.json'),
                  {str(dep): sha(Path(aliases.get(str(dep), dep))) for dep in sorted(actual)})
        if (root_overlay or retained_overlay) and path == root_object:
            assert aliases[str(native_root)] == str(staged / ROOT_READER)
            assert aliases[str(native_window)] == str(staged / ROOT_WINDOW)
            before_deps = {Path(relocate(str(dep))) for dep in compile_inputs(path, recipe['cwd'])}
            after_deps = compile_inputs(target, cwd)
            expected = (before_deps | {staged / name for name in new_sources} | {native_window}
                        if root_overlay else before_deps)
            assert after_deps == expected, (after_deps - expected, expected - after_deps)
            write(home / 'root-dependencies.json',
                  {str(dep): sha(Path(aliases.get(str(dep), dep))) for dep in sorted(after_deps)})
        if path == parent_scene:
            expected = {Path(relocate(str(dep))).resolve() for dep in compile_inputs(path, recipe['cwd'])}
            if manual_scene:
                expected |= {staged/name for name in new_sources}
            if manual_live:
                expected.remove(staged / 'ZornScanoutLive348.h')
            if dynamic_two_te:
                expected.add(staged / 'ZornScanoutLive348.h')
            actual = compile_inputs(target, cwd)
            if launch_trace:
                expected |= {staged / LAUNCH_STATE, staged / LAUNCH_HEADER}
            if ordinary_scanout:
                expected.add(staged / 'ZornPresentTrace245.h')
            if vig_geometry:
                expected.add(staged / VIG_GEOMETRY)
            if qseed_round_trip or qseed_trace or duration_change or logical_scanout:
                expected |= {staged / name for name in new_sources}
            assert actual == expected and staged / SCENE in actual, (actual - expected, expected - actual)
            write(home / 'scene-dependencies.json', {str(dep): sha(dep) for dep in sorted(actual)})
        if path == parent_display:
            originals = {Path(relocate(str(dep))).resolve(): dep for dep in compile_inputs(path, recipe['cwd'])}
            actual = compile_inputs(target, cwd)
            added = {staged / name for name in new_sources} if logical_scanout or logical_partial_seed or optical_markers else set()
            if optical_markers:
                added.add(staged / 'record-identity/ZornPlatformTrialIdentity26.h')
            assert actual == originals.keys() | added and any(dep.name == FRAMEBUFFER for dep in actual)
            if recompile_display:
                assert staged / FRAMEBUFFER in actual
            prior_display_deps = (read(pinned('display_dependencies'))
                                  if retained_data or known_image_wb or owner_prefix or physical_cache or logical_scanout or logical_partial_seed or logical_pairs or extended_manual or extended_owner or long_two_te or ordinary_tail or optical_markers or optical_pairs or present_rate or readable_rate or direct_logical_source or direct_source_successor or deferred_kept_clear or manual_link_timing or confirmed_rgb or optical_rows or replaced_overlay or ordinary_probe_plan or dsi_busy_timing or post_refresh_copies or overlay_cutover or manual_pace_hint or ordinary_deadline or restore_rows or cdc_display_tail or producer_budget or ordinary_front or cadence_trace or serial_tail or first_frame or publish_window or admission_wake or cadence_sample or native_scan or wait_reasons or single_preflight or board_owner or active_client or vm_variant or indexed_owner or surface_cursor or ordinary_cost or render_timing or scale_trial or frame_scan or single_claim or flat_pair or native_first or native_probe or cadence_owner or cadence_pair or restored_serial_shot or dynamic_two_te or inherited_te_window or two_te_fault or two_te_idle or two_te_bounded_poll or known_metal_journal or known_metal_budget or desktop_material or two_te_arm_epoch or manual_ordinary_owner or known_metal_root else None)
            changed_display = {staged / name for name in patched_sources}
            if retained_data or known_image_wb or owner_prefix or physical_cache or extended_owner or long_two_te or ordinary_tail or optical_pairs or present_rate or readable_rate or direct_logical_source or direct_source_successor or deferred_kept_clear or manual_link_timing or confirmed_rgb or optical_rows or replaced_overlay or ordinary_probe_plan or dsi_busy_timing or post_refresh_copies or overlay_cutover or manual_pace_hint or ordinary_deadline or restore_rows or cdc_display_tail or producer_budget or ordinary_front or cadence_trace or serial_tail or first_frame or publish_window or admission_wake or cadence_sample or native_scan or wait_reasons or single_preflight or board_owner or active_client or vm_variant or indexed_owner or surface_cursor or ordinary_cost or render_timing or scale_trial or frame_scan or single_claim or flat_pair or native_first or native_probe or cadence_owner or cadence_pair or restored_serial_shot or dynamic_two_te or inherited_te_window or two_te_fault or two_te_idle or two_te_bounded_poll or known_metal_journal or known_metal_budget or desktop_material or two_te_arm_epoch or manual_ordinary_owner or known_metal_root:
                changed_display.update(staged / 'record-identity' / name for name in identities)
            for dep in sorted(actual - added - changed_display - {sustained_dep}):
                expected_digest = prior_display_deps[str(originals[dep])] if prior_display_deps else sha(originals[dep])
                exact(Path(aliases.get(str(dep), dep)), expected_digest)
            write(home / 'display-dependencies.json',
                  {str(dep): sha(Path(aliases.get(str(dep), dep))) for dep in sorted(actual)})
        if board_owner and path == board_object:
            actual = compile_inputs(target, cwd)
            assert actual == compile_inputs(path, recipe['cwd']) and board_sources.keys() <= actual
            previous = read(pinned('board_dependencies'))
            assert set(map(str, actual)) == set(previous)
            parent_files = effective_files(recipe['arguments'])
            current_files = effective_files(args)
            verified = {}
            for dep in actual:
                prior_file = parent_files.get(dep, dep)
                used = current_files.get(dep, dep)
                # Historical board manifests also recorded virtual names.
                # Check that origin and compare the effective compiler input.
                assert previous[str(dep)] in {sha(prior_file), sha(dep)}
                if dep in board_sources:
                    assert used == board_sources[dep]
                    exact(prior_file, sha(source / used.relative_to(staged)))
                else:
                    exact(used, sha(prior_file))
                verified[str(dep)] = sha(used)
            write(home / 'board-dependencies.json', verified)
        if (duration_change or manual_link_timing) and object_name == 'ZornGen7DarwinBoardOwner':
            actual = compile_inputs(target, cwd)
            assert actual == {Path(relocate(str(dep))).resolve() for dep in compile_inputs(path, recipe['cwd'])}
            assert sustained_dep in actual and aliases.get(str(sustained_dep), str(sustained_dep)) == str(staged / SUSTAINED)
            write(home / 'board-dependencies.json',
                  {str(dep): sha(Path(aliases.get(str(dep), dep))) for dep in sorted(actual)})
        if retained_data and path == core:
            original_deps = compile_inputs(path, recipe['cwd'])
            assert compile_inputs(target, cwd) == {Path(relocate(str(dep))).resolve() for dep in original_deps} | extra
        for name in dependencies[path] & identities:
            assert {aliases.get(str(dep), str(dep)) for dep in resolved if dep.name == name} == {
                str(staged / 'record-identity' / name)}
        return target

    with ThreadPoolExecutor(max_workers=4) as pool:
        objects_by_input = dict(zip(dependencies, pool.map(compile_object, dependencies), strict=True))
    if physical_cache:
        patched_cache = exact(staged / NATIVE_CACHE_CPU, native_cache_review['changed_source_sha256'])
        test = exact(patch.with_name('check.py'), native_cache_review['tests_sha256'])
        subprocess.run([sys.executable, '-B', test, cache_source, patched_cache], check=True)
        target = objects / cache_object.name
        overlay = objects / 'native-cache-cpu.vfs.json'
        write(overlay, {'version': 0, 'use-external-names': False, 'roots': [
            {'type': 'file', 'name': str(cache_source), 'external-contents': str(patched_cache)}]})
        args_cache = recipe['arguments'] + ['-ivfsoverlay', str(overlay), '-MD', '-MF', str(target.with_suffix('.d'))]
        assert args_cache.count(str(cache_source)) == 1 and '--target=arm64e-apple-ios26.0.0' in args_cache
        release.new_output_paths(args_cache, target)
        write(target.with_suffix('.command.json'), dict(arguments=args_cache, cwd=recipe['directory'],
              prior_recipe=str(cache_recipe), prior_recipe_sha256=sha(cache_recipe)))
        release.checked(args_cache, cwd=recipe['directory'], log=target.with_suffix('.log'))
        old_deps = {(Path(recipe['directory']) / word).resolve() for word in cache_object.with_suffix('.cpd').read_text().partition(':')[2].split()
                    if word != chr(92) and not word.endswith(':')}
        deps = compile_inputs(target, recipe['directory'])
        assert old_deps == deps and cache_source in deps
        write(home / 'native-cache-cpu-dependencies.json', {
            str(dep): sha(patched_cache if dep == cache_source else dep) for dep in sorted(deps)})
        objects_by_input[cache_object] = target
    if manual_end:
        platform, = (obj for obj in ledger if obj.name.endswith('-ZornPlatformTrial26.o'))
        recipe_path = Path(str(platform) + '.command.json')
        recipe = read(recipe_path)
        args_platform = list(recipe['arguments'])
        origin, = (Path(a) for a in args_platform if a.endswith('/ZornPlatformTrial26.c'))
        exact(origin, '6941b2c48e826f86e2052256350d58aa054cb3eec95525a2189b7acef841e7bd')
        manual_src = staged / origin.name
        assert not manual_src.exists()
        shutil.copyfile(origin, manual_src)
        subprocess.run(['git','apply','--whitespace=error', patch.with_name('platform.patch')], cwd=staged, check=True)
        args_platform[args_platform.index(str(origin))] = str(manual_src)
        target = objects / platform.name
        release.new_output_paths(args_platform, target)
        write(Path(str(target)+'.command.json'), dict(arguments=args_platform, cwd=recipe['cwd'],
              prior_recipe=str(recipe_path), prior_recipe_sha256=sha(recipe_path)))
        release.checked(args_platform, cwd=recipe['cwd'], log=target.with_suffix('.log'))
        assert compile_inputs(target, recipe['cwd']) - {manual_src} == compile_inputs(platform, recipe['cwd']) - {origin}
        objects_by_input[platform] = target
        changed.add(origin.name)
        patched_origins[origin.name] = origin
    assert parent_display in ledger and (parent_display in objects_by_input) == (recompile_display or duration_change)
    display = objects_by_input.get(parent_display, parent_display)
    assert REFRESH_ARG in read(Path(str(display) + '.command.json'))['arguments']
    live_recipe = Path(before['live_te_compile_recipe'])
    scene = objects_by_input[parent_scene]
    live_recipe = scene.with_name(scene.name + '.command.json')
    live_te = 0 if manual_live or foreground or root_overlay or retained_overlay else 2
    assert f'-DZORN_SCANOUT_TEST_TE={live_te}' in read(live_recipe)['arguments']
    bindings = home / 'inputs.json'
    write(bindings, dict(boot_tag=tag, previous_boot_tag=oldtag, live_te=live_te, mode_default_hz=120, device_ready=False,
                         live_te_compile_recipe=str(live_recipe), refresh_compile_recipe=str(display) + '.command.json',
                         baseline_version=baseline['version'],
                         parent_release_sha256=sha(parent_manifest), parent_native_receipt_sha256=sha(parent_receipt),
                         candidate_patch_sha256=sha(patch) if not known_metal_root else None,
                         root_overlay_receipt_sha256=sha(args.root_overlay_receipt) if replace_root_pages else None,
                         affected_dependencies=len(objects_by_input),
                         added_sources=new_sources,
                         changed_sources={name: dict(before=sha(sysctl_overlay_source if name == SYSCTL else
                                                               patched_origins.get(name, source / name)),
                                                     after=sha(staged / name))
                                          for name in sorted(changed)},
                         recompiled={str(p): sha(p) for p in objects_by_input.values()}))
    filelist_index = link.index('-filelist') + 1
    old_list = [Path(line) for line in Path(link[filelist_index]).read_text().splitlines()]
    direct = [Path(arg) for arg in link if Path(arg) in ledger]
    assert len(old_list) + len(direct) == len(ledger) and set(old_list + direct) == ledger.keys()
    new_list = home / 'link.filelist'
    new_list.write_text(''.join(f'{objects_by_input.get(p, p)}\n' for p in old_list))
    link = [str(objects_by_input.get(Path(arg), arg)) for arg in link]
    link[filelist_index] = str(new_list)
    kernel = work / 'kernel/kernel.macho'
    kernel.parent.mkdir(parents=True)
    link[link.index('-o') + 1] = str(kernel)
    write(home / 'link-command.json', link)
    release.checked(link, cwd=home, log=home / 'link.log')
    # The linked kernel headers are release metadata. The linker rejects
    # unresolved references, and nm checks the generated symbol table.
    with kernel.open('rb') as file:
        assert file.read(16).hex() == 'cffaedfe0c000001020000c002000000'
    assert not subprocess.check_output(['xcrun', 'nm', '-u', kernel]).strip()
    receipt = work / 'kernel/native-inputs.json'
    write(receipt, dict(kernel_sha256=sha(kernel), compile_level='incremental', cpu_page_bytes=16384,
                        profile=PROFILE, objects=len(ledger), undefined_symbols=0,
                        recompiled=len(objects_by_input), retained=len(ledger) - len(objects_by_input),
                        inputs_sha256=sha(bindings), device_ready=False,
                        link_objects={str(objects_by_input.get(p, p)): sha(objects_by_input[p]) if p in objects_by_input else digest
                                      for p, digest in ledger.items()}))
    release.pack(project, work, project / 'uefi-zorn')
    sys.path.insert(0, str(project / 'UniXNU-upstream-630b85a307f1/scripts'))
    from unixnu import pipeline
    context = SimpleNamespace(work=work, name='zorn', config_name='zorn_ios26_defconfig', board={})
    files = pipeline.outputs(context)
    manifest = pipeline.write_manifest(context, {}, [patch], files)
    pipeline.verify(context, files, manifest)
    result = dict(boot_tag=tag, artifact=str(manifest), package_sha256=sha(manifest), source=str(staged),
                  input_manifest=str(bindings), link_receipt=str(receipt), kernel_sha256=sha(kernel),
                  compile_objects=len(objects_by_input), total_link_objects=len(ledger), device_ready=False)
    write(home / 'verified-offline.json', result)
    shutil.copyfile(__file__, home / 'replay.py')
    print(json.dumps(result))


if __name__ == '__main__':
    main()
