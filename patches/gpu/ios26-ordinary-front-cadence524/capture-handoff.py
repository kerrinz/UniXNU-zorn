"""Capture the native front-buffer handoff on the host camera during one claimed boot."""
import argparse
import hashlib
import json
from pathlib import Path
import runpy
import shutil
import subprocess
import time


def capture(out):
    bundle = json.loads((out / 'bundle.json').read_text())
    run = json.loads((out / 'trial/run.json').read_text())
    ready = json.loads((out / 'ready.json').read_text())
    if (ready['scope'] != run['scope'] or ready['scope'] != bundle['scope']
            or ready['boot_sha256'] != bundle['pins']['boot']['sha256']
            or run['boot_attempts'] != 1 or bundle['serial'] != '92988a43'):
        raise ValueError('One claimed K80 boot required')
    source = bundle['pins']['optical_capture']
    backend = Path(source['path'])
    if hashlib.sha256(backend.read_bytes()).hexdigest() != source['sha256']:
        raise ValueError('Camera recipe digest differs')
    camera = runpy.run_path(str(backend))
    boot = (out / 'trial/fastboot.txt').stat().st_mtime
    start = boot + 125
    while (remaining := start - time.time()) > 0:
        time.sleep(min(1, remaining))
    delay = time.time() - boot
    if not 125 <= delay <= 130 or shutil.disk_usage(out).free < camera['MIN_FREE_BYTES']:
        raise ValueError('Missed capture window or insufficient free space')
    video = out / 'handoff.mp4'
    args = [shutil.which('ffmpeg'), '-nostdin', '-hide_banner', '-loglevel', 'warning', '-n',
            '-f', 'avfoundation', '-pixel_format', 'uyvy422', '-framerate', '30',
            '-i', 'USB  Camera:none', *camera['encoder_args'](video)]
    with (out / 'handoff-camera.stderr').open('xb') as err:
        subprocess.run(args, stdout=err, stderr=err, timeout=camera['DURATION_SECONDS']+15, check=True)
    duration = float(subprocess.check_output(['ffprobe','-v','error','-select_streams','v:0',
        '-show_entries','stream=duration','-of','default=noprint_wrappers=1:nokey=1',video],timeout=10))
    size = video.stat().st_size
    if not camera['DURATION_SECONDS']-3 <= duration <= camera['DURATION_SECONDS']+1 or not 0 < size <= camera['MAX_VIDEO_BYTES']:
        raise ValueError('Invalid optical archive length')
    receipt = dict(scope=run['scope'], boot_sha256=ready['boot_sha256'], start_after_fastboot_s=delay,
                   duration_s=duration, video=str(video), bytes=size, sha256=hashlib.sha256(video.read_bytes()).hexdigest())
    with (out/'handoff-camera.json').open('x') as f:
        json.dump(receipt, f, indent=2)
        f.write('\n')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('observation', type=Path)
    capture(parser.parse_args().observation.resolve())
