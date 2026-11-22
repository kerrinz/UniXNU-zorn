"""Capture the same lock-screen area across display release in one claimed boot."""
from pathlib import Path
import hashlib
import json
import runpy
import shutil
import subprocess
import sys
import time

out = Path(sys.argv[1]).resolve()
read = lambda name: json.loads((out/name).read_bytes())
bundle, ready, trial = (read(n) for n in ('bundle.json','ready.json','trial/run.json'))
assert bundle['serial'] == '92988a43' and trial['boot_attempts'] == 1
assert ready['scope'] == trial['scope'] == bundle['scope']
assert ready['boot_sha256'] == bundle['pins']['boot']['sha256']
pin = bundle['pins']['optical_capture']
source = Path(pin['path'])
assert hashlib.sha256(source.read_bytes()).hexdigest() == pin['sha256']
backend = runpy.run_path(str(source))
boot = (out/'trial/fastboot.txt').stat().st_mtime
video = out/'display-tail.mp4'
while (remaining := boot + 271 - time.time()) > 0:
    time.sleep(min(1, remaining))
start = time.time()-boot
assert 271 <= start < 273 and not video.exists() and shutil.disk_usage(out).free >= backend['MIN_FREE_BYTES']
args = backend['encoder_args'](video)
assert args[args.index('-t')+1] == str(backend['DURATION_SECONDS'])
args[args.index('-t')+1] = '43'
cmd = [shutil.which('ffmpeg'),'-nostdin','-hide_banner','-loglevel','warning','-n','-f','avfoundation',
       '-pixel_format','uyvy422','-framerate','30','-i','USB  Camera:none',*args]
with (out/'display-tail-camera.stderr').open('xb') as err:
    subprocess.run(cmd,stdout=err,stderr=err,check=True,timeout=58)
duration=float(subprocess.check_output(['ffprobe','-v','error','-select_streams','v:0','-show_entries',
                                        'stream=duration','-of','default=noprint_wrappers=1:nokey=1',video]))
assert 41 <= duration <= 44 and 0 < video.stat().st_size <= backend['MAX_VIDEO_BYTES']
with (out/'display-tail-camera.json').open('x') as f:
    json.dump(dict(scope=trial['scope'],boot_sha256=ready['boot_sha256'],start_after_fastboot_s=start,
                   duration_s=duration,video=str(video),sha256=hashlib.sha256(video.read_bytes()).hexdigest()),f,indent=2)
