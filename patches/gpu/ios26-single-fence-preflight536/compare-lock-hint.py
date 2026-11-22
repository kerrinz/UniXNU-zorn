"""Compare observed lock-hint fades in matched camera windows of two boots."""
import hashlib
import json
from pathlib import Path
import runpy
import subprocess
import sys

window = runpy.run_path(str(Path(__file__).resolve().parents[1] /
                           'ios26-board-display-owner534/inspect-lock-hint.py'))['window']


def inspect(path):
    evidence = json.loads(path.read_bytes())
    camera = evidence['handoff_camera']
    assert evidence['boot_sha256'] == camera['boot_sha256'] and camera['scope'] == evidence['scope']
    assert 115 <= camera['start_after_fastboot_s'] <= 120
    video = Path(camera['video'])
    with video.open('rb') as stream:
        assert hashlib.file_digest(stream, 'sha256').hexdigest() == camera['sha256']
    info = json.loads(subprocess.check_output(['ffprobe', '-v', 'error', '-select_streams', 'v:0',
        '-show_entries', 'stream=width,height:frame=pts_time', '-of', 'json', video]))
    assert info['streams'] == [{'width': 1280, 'height': 720}]
    pts = [float(row['pts_time']) for row in info['frames']]
    assert all(0 < b-a < .5 for a,b in zip(pts,pts[1:]))
    raw = subprocess.check_output(['ffmpeg', '-v', 'error', '-i', video, '-vf',
        'crop=56:120:992:348,format=gray', '-fps_mode', 'passthrough', '-f', 'rawvideo', '-'])
    size = 56 * 120
    assert len(raw) == len(pts) * size
    def values(left, right):
        offsets = [y*56+x for y in range(2,119,2) for x in range(left,right,2)]
        quantile = len(offsets)*9//10
        return [sorted(raw[base+k] for k in offsets)[quantile] for base in range(0,len(raw),size)]
    samples = list(zip(pts, values(4,22), values(35,52), strict=True))
    windows = {}
    for start in (30,60,90,120):
        try:
            windows[start] = window(samples,start,start+20)
        except ValueError as exc:
            windows[start] = {'unusable':str(exc)}
    return dict(boot_tag=evidence['boot_tag'],video_sha256=camera['sha256'],windows=windows)


if __name__ == '__main__':
    print(json.dumps([inspect(Path(p)) for p in sys.argv[1:]],indent=2))
