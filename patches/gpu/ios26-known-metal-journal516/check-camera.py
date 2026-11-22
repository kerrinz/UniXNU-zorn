#!/usr/bin/env python3
"""Check the 4x4 Metal checkerboard at the camera positions calibrated on v514."""
import argparse
import hashlib
import json
from pathlib import Path
import statistics
import subprocess


def inspect(directory, seconds):
    receipt = json.loads((directory / 'camera.json').read_text())
    ready = json.loads((directory / 'ready.json').read_text())
    if (receipt['scope'], receipt['boot_sha256']) != (ready['scope'], ready['boot_sha256']):
        raise ValueError('Camera and boot identities differ')
    video = directory / 'camera.mp4'
    with video.open('rb') as stream:
        digest = hashlib.file_digest(stream, 'sha256').hexdigest()
    if digest != receipt['sha256'] or not 0 <= seconds < receipt['duration_seconds']:
        raise ValueError('Camera bytes or seek time differ from the capture')
    pixels = subprocess.check_output([
        'ffmpeg', '-v', 'error', '-nostdin', '-ss', str(seconds), '-i', str(video),
        '-frames:v', '1', '-f', 'rawvideo', '-pix_fmt', 'rgb24', '-'], timeout=30)
    if len(pixels) != 1280 * 720 * 3:
        raise ValueError('Expected the calibrated 1280x720 frame')
    cells = []
    for row, y in enumerate((251, 357, 466, 563)):
        for column, x in enumerate((278, 520, 752, 960)):
            offsets = [(v * 1280 + u) * 3 for v in range(y-4, y+5) for u in range(x-4, x+5)]
            red, green, blue = (statistics.median(pixels[i+c] for i in offsets) for c in range(3))
            magenta = (row + column) % 2 == 0
            contrast = min(red, blue) - green if magenta else green - max(red, blue)
            cells.append(dict(x=x, y=y, rgb=[red, green, blue], contrast=contrast, matched=contrast >= 64))
    return dict(scope=ready['scope'], boot_sha256=ready['boot_sha256'], video_sha256=digest,
                video_seek_seconds=seconds, frame_rgb_sha256=hashlib.sha256(pixels).hexdigest(),
                cells=cells, matched_cells=sum(cell['matched'] for cell in cells))


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('observation', type=Path)
    parser.add_argument('seconds', type=float)
    args = parser.parse_args()
    print(json.dumps(inspect(args.observation, args.seconds), indent=2))
