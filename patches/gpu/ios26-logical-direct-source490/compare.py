#!/usr/bin/env python3
"""Compare v489/v490 stages from independently checked runs, without a matched-workload claim."""
import hashlib
import json
from pathlib import Path
import statistics
import sys


def digest(path):
    with Path(path).open('rb') as handle:
        return hashlib.file_digest(handle, 'sha256').hexdigest()


def checked(path, version):
    report = json.loads(path.read_text())
    candidate_input = report['candidate']
    candidate = json.loads(Path(candidate_input['path']).read_text())
    if (digest(candidate_input['path']) != candidate_input['sha256']
            or candidate['version'] != version or report['version'] != version
            or candidate['boot']['sha256'] != report['boot_sha256']
            or candidate['boot_tag'] != report['boot_tag']):
        raise ValueError('Expected exact v489/v490 candidate identities')
    if (report['recovery']['protected_pairs'] != 7 or report['recovery']['adb_server_port'] != 5037
            or not report['cdc']['known_task_complete'] or not report['completed_transfer_timing']['session']['restored']):
        raise ValueError('Known GPU task, restored presentation and protected Recovery required')
    return report, candidate


def metrics(report):
    cdc = report['cdc']
    scene = cdc['sustained_DSI']
    stage = cdc['staging']
    phases = report['completed_transfer_timing']['session']['phases']
    gap = report['presenter_gap']['session']
    bins = report['confirmed_DSI_and_RGB_changes_by_second']['bins']
    elapsed = scene['stop_us'] - scene['start_us']
    completed = scene['completed']
    counts = [row['completed_DSI'] for row in bins if row['duration_us'] == 1000000]
    if (not 47000000 <= elapsed <= 49000000 or completed <= 1 or len(counts) < 47
            or completed != sum(row['completed_DSI'] for row in bins)
            or completed != stage['direct_DSI_completions'] + stage['staged_DSI_completions']
            or gap['gaps'] != completed-1 or stage['start_us'] != scene['start_us']):
        raise ValueError('Stage, gap or cadence does not cover the same full window')
    active = [count for count in counts if count]
    return dict(boot_tag=report['boot_tag'], boot_sha256=report['boot_sha256'], elapsed_seconds=elapsed/1e6,
                completed_DSI=completed, completed_DSI_per_second=completed*1e6/elapsed,
                median_active_second_DSI=statistics.median(active),
                zero_completion_full_seconds=len(counts)-len(active),
                sampled_RGB_changes=sum(row['sampled_RGB_changes'] for row in bins),
                snapshots=stage['snapshots'], snapshot_bytes=stage['bytes_copied'],
                mean_snapshot_us=stage['mean_snapshot_us'],
                mean_draw_including_any_snapshot_us=(stage['staged_draw_total_us']+stage['direct_draw_total_us'])/completed,
                mean_queue_to_draw_us=phases['queue_to_draw']['mean_us'],
                mean_ready_to_program_us=phases['ready_to_program']['mean_us'],
                mean_program_to_DSI_us=phases['program_to_completion']['mean_us'],
                mean_GPU_progress_wait_us=gap['parts_us']['gpu_progress_sleep']/gap['gaps'],
                mean_queue_sleep_us=gap['parts_us']['queue_sleep']/gap['gaps'],
                recovered_seconds=report['recovery']['duration_seconds'])


def compare(before, after):
    baseline, old = checked(before, 489)
    trial, new = checked(after, 490)
    if (new['baseline']['sha256'] != baseline['candidate']['sha256']
            or old['original_root_sha256'] != new['original_root_sha256']
            or old['live_te'] != new['live_te'] or old['long_dsi_duration_us'] != new['long_dsi_duration_us']):
        raise ValueError('Candidates do not share the reviewed display profile and root')
    reference, direct = metrics(baseline), metrics(trial)
    if reference['snapshots'] <= 0 or direct['snapshots'] or direct['snapshot_bytes']:
        raise ValueError('The measured runs do not exercise the intended staging contrast')
    return dict(v489=reference, v490=direct,
                matched_workload=False, physical_UI_fps_measured=False,
                method='48-second manual post-boot lock-screen windows; actual scene motion and scheduling may differ; average draw already includes any snapshot on that path')


if __name__ == '__main__':
    if len(sys.argv) != 3:
        raise SystemExit('Usage: compare.py v489/evidence-verified.json v490/evidence-verified.json')
    print(json.dumps(compare(*(Path(path) for path in sys.argv[1:])),indent=2))
