"""Track the bright home indicator before measuring the adjacent lock hint."""
from pathlib import Path
import json
import re
import runpy
import subprocess
import sys
import hashlib

window=runpy.run_path(str(Path(__file__).resolve().parents[1] /
                          'ios26-board-display-owner534/inspect-lock-hint.py'))['window']
# A bright, narrow bar with dark space to both sides. The cable and bezel
# extend outside these limits, and do not have the bar's width or contrast.
bar=re.compile(rb'(?<=[\x00-\x9f])[\xa0-\xff]{5,12}(?=[\x00-\x9f])')


def locate(row):
    for match in reversed(list(bar.finditer(row))):
        left,right=match.span()
        if (50 <= left <= 111 and max(row[left-4:left-1])<135 and max(row[right+1:right+4])<135
                and max(match.group())>=230):
            return (left+right-1)//2
    return None


def measure(frame):
    centers=[]
    for y in (10,30,50,70):
        x=locate(frame[y*144:(y+1)*144])
        if x is not None: centers.append((y,x))
    if len(centers)<3: return None
    (a,x),(b,z)=centers[0],centers[-1]
    slope=(z-x)/(b-a)
    if abs(slope)>.18 or any(abs(c-x-(y-a)*slope)>2 for y,c in centers):return None
    hint=[];control=[]
    for y in range(4,80,2):
        center=round(x+(y-a)*slope)
        start=y*144+center
        hint.extend(frame[start-43:start-14:2])
        control.extend(frame[start-1:start+2])
    hint.sort();control.sort()
    return hint[len(hint)*9//10],control[len(control)*9//10]


def inspect(path):
    record=json.loads(path.read_bytes());cam=record['handoff_camera'];v=Path(cam['video'])
    with v.open('rb') as f: assert hashlib.file_digest(f,'sha256').hexdigest()==cam['sha256']
    assert cam['boot_sha256']==record['boot_sha256'] and cam['scope']==record['scope'] and 115<=cam['start_after_fastboot_s']<=120
    meta=json.loads(subprocess.check_output(['ffprobe','-v','error','-select_streams','v:0','-show_entries',
        'stream=width,height:frame=pts_time','-of','json',v]))
    assert meta['streams']==[dict(width=1280,height=720)]
    times=[float(r['pts_time']) for r in meta['frames']]
    assert all(0<b-a<.5 for a,b in zip(times,times[1:]))
    size=144*80
    raw=subprocess.check_output(['ffmpeg','-v','error','-i',v,'-vf','crop=144:80:960:368,format=gray',
                                 '-fps_mode','passthrough','-f','rawvideo','-'])
    assert len(raw)==size*len(times)
    groups={}
    for begin in (30,60,90,120):
        samples=[];missing=0
        for i,t in enumerate(times):
            if not begin<=t<begin+20:continue
            value=measure(raw[i*size:(i+1)*size])
            if value is None:missing+=1
            else:samples.append((t,*value))
        try:
            if missing: raise ValueError('Indicator not continuously located')
            groups[begin]=window(samples,begin,begin+20)
        except ValueError as exc: groups[begin]=dict(unusable=str(exc),missing=missing)
    return dict(boot_tag=record['boot_tag'],video_sha256=cam['sha256'],windows=groups)


if __name__=='__main__':
    print(json.dumps([inspect(Path(arg)) for arg in sys.argv[1:]],indent=2))
