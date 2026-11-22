#!/usr/bin/env python3
"""Capture a bounded optical clip alongside an existing K80 trial."""
import argparse
import hashlib
import json
from pathlib import Path
import shutil
import subprocess
import time

START_SECONDS = 68
DURATION_SECONDS = 150
MAX_VIDEO_BYTES = 8 * 1024**2
MIN_FREE_BYTES = 96 * 1024**2


def encoder_args(output):
    return ['-an', '-t', str(DURATION_SECONDS), '-vf', 'scale=1280:-2',
            '-c:v', 'libx264', '-preset', 'veryfast', '-b:v', '240k', '-maxrate', '330k',
            '-bufsize', '660k', '-pix_fmt', 'yuv420p', '-g', '30',
            '-movflags', '+frag_keyframe+empty_moov+default_base_moof',
            '-fs', str(MAX_VIDEO_BYTES), str(output)]


def capture(out):
    bundle = json.loads((out/'bundle.json').read_text())
    run = json.loads((out/'trial/run.json').read_text())
    fastboot = out/'trial/fastboot.txt'
    if run['scope'] != bundle['scope'] or run['boot_attempts'] != 1 or bundle['serial'] != '92988a43':
        raise ValueError('Expected an active one-shot K80 trial')
    boot_return = fastboot.stat().st_mtime
    begin = boot_return + START_SECONDS
    while time.time() < begin:
        time.sleep(min(0.5, max(0, begin-time.time())))
    started = time.time()
    delay = started - boot_return
    if not START_SECONDS <= delay <= 75 or shutil.disk_usage(out).free < MIN_FREE_BYTES:
        raise RuntimeError('Camera start window expired or host storage is insufficient')
    video = out/'camera.mp4'
    command = [shutil.which('ffmpeg') or 'ffmpeg', '-nostdin', '-hide_banner', '-loglevel', 'warning', '-n',
        '-f', 'avfoundation', '-pixel_format', 'uyvy422', '-framerate', '30', '-i', 'USB  Camera:none',
        *encoder_args(video)]
    with (out/'camera-start-epoch.txt').open('x') as stamp:
        stamp.write(f'{started:.6f}\n')
    with (out/'camera.stderr').open('xb') as error:
        subprocess.run(command,stdout=error,stderr=error,check=True,timeout=DURATION_SECONDS+15)
    size = video.stat().st_size
    if not 0 < size <= MAX_VIDEO_BYTES:
        raise ValueError('Optical clip exceeded its storage bound')
    duration = float(subprocess.check_output(
        ['ffprobe','-v','error','-select_streams','v:0','-show_entries','stream=duration',
         '-of','default=noprint_wrappers=1:nokey=1',str(video)],timeout=10))
    if not DURATION_SECONDS-3 <= duration <= DURATION_SECONDS+1:
        raise ValueError('Optical capture ended early')
    with video.open('rb') as stream:
        digest = hashlib.file_digest(stream,'sha256').hexdigest()
    receipt = dict(returncode=0, scope=bundle['scope'], boot_sha256=bundle['pins']['boot']['sha256'],
                   command=command, seconds_since_fastboot_return=delay,
                   sha256=digest, bytes=size, duration_seconds=duration, byte_cap=MAX_VIDEO_BYTES)
    with (out/'camera.json').open('x') as stream:
        json.dump(receipt,stream,indent=2)
        stream.write('\n')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('observation', type=Path)
    args = parser.parse_args()
    capture(args.observation.resolve())


if __name__ == '__main__':
    main()
