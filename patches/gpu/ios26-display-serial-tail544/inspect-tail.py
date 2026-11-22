"""Compare optical lock-hint levels on either side of the host restore receipt."""
from pathlib import Path
import hashlib
import json
import runpy
import subprocess
import sys

scope=Path(sys.argv[1])
camera=json.loads((scope/'display-tail-camera.json').read_bytes())
arrival=json.loads((scope/'cdc-tail-host-time.json').read_bytes())
device=json.loads((scope/'native-verified.json').read_bytes())
assert camera['scope']==device['scope']
assert camera['boot_sha256']==arrival['boot_sha256']==device['boot_sha256']
assert arrival['boot_tag']==device['boot_tag']
raw=(scope/'trial/cdc.raw').read_bytes()
assert hashlib.sha256(raw).hexdigest()==device['raw']['sha256']
for key,row in arrival['rows'].items():
    payload=raw[row['start']:row['end']]
    assert hashlib.sha256(payload).hexdigest()==row['sha256']
    if key=='28':assert b',au521=' in payload and b',af543=' in payload
video=Path(camera['video'])
assert hashlib.sha256(video.read_bytes()).hexdigest()==camera['sha256']
tool=Path(__file__).resolve().parent.parent/'ios26-table-page-index537/track-lock-hint.py'
tracker=runpy.run_path(str(tool))
times=[float(f['pts_time']) for f in json.loads(subprocess.check_output([
    'ffprobe','-v','error','-select_streams','v:0','-show_entries','frame=pts_time','-of','json',video]))['frames']]
assert all(0<b-a<.5 for a,b in zip(times,times[1:]))
frames=subprocess.check_output(['ffmpeg','-v','error','-i',video,'-vf','crop=144:80:960:368,format=gray',
                               '-fps_mode','passthrough','-enc_time_base','1:1000000','-f','rawvideo','-'])
stride=144*80
assert len(frames)==len(times)*stride
anchor=arrival['rows']['28']['first_seen_s']-camera['start_after_fastboot_s']
result={}
for name,first,last in [('before_receipt',anchor-14,anchor-6),('after_receipt',anchor+2,anchor+10)]:
    rows=[]; missing=0; runs=[[]]
    for i,t in enumerate(times):
        if first<=t<last:
            val=tracker['measure'](frames[i*stride:(i+1)*stride])
            if val is None or val[1]<230:
                missing+=1
                if runs[-1]:runs.append([])
            else:
                rows.append((t,*val))
                runs[-1].append(rows[-1])
    try:
        if missing:raise ValueError('Indicator not continuously located')
        result[name]=tracker['window'](rows,first,last)
    except ValueError as exc:
        # Only count complete fades inside a continuous tracked run. A
        # missing observation breaks the cycle. Never bridge that gap.
        clean=[r for r in runs if r and max(x[2] for x in r)-min(x[2] for x in r)<=12]
        cycles={'rise':[], 'fall':[]}
        fades=tracker['window'].__globals__['fades']
        for run in clean:
            for direction,levels in fades(run,55,235,16).items():
                cycles[direction].extend(levels)
        result[name]=dict(full_window_unusable=str(exc),missing=missing,tracked=len(rows),
                          complete_run_levels_step16=cycles,
                          tracked_run_lengths=[len(r) for r in clean])
print(json.dumps(dict(boot_tag=device['boot_tag'],camera=camera,arrival=arrival,windows=result,
    scope='Host receipt time and camera process launch provide an approximate anchor. Intermediate lock-hint luminance levels in camera exposures; no absolute physical frame rate.'),indent=2))
