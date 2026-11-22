#!/usr/bin/env python3
"""Check ScreenProbe clock evidence using archived videos and synthetic clocks."""
import argparse
from fractions import Fraction
import hashlib
import json
from pathlib import Path
import runpy
import subprocess
import sys


HERE = Path(__file__).resolve().parent
COMPARE = HERE/'compare-ios26-screen-fps.py'


def stream(path):
    data = json.loads(subprocess.check_output([
        'ffprobe','-v','error','-protocol_whitelist','file,pipe','-select_streams','v:0',
        '-show_frames','-show_streams','-show_entries','stream=time_base,r_frame_rate:frame=pts',
        '-of','json',str(path)],timeout=15))
    track, = data['streams']
    base = Fraction(track['time_base'])
    stamps = [int(frame['pts']) for frame in data['frames']]
    return track, base, stamps


def digest(path):
    with path.open('rb') as data:
        return hashlib.file_digest(data,'sha256').hexdigest()


def clock(path, scale, error):
    _, base, stamps = stream(path)
    times = [10**12 + int((pts-stamps[0])*base*scale*10**9) for pts in stamps]
    return dict(version=1, video_sha256=digest(path), clock='independent_monotonic_ns',
                video_pts_time_base=[base.numerator,base.denominator],
                timestamp_uncertainty_ns=error, frames=[list(row) for row in zip(stamps,times,strict=True)])


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ('pair','v7-logs','optical-clips','archived-camera','out'):
        parser.add_argument(f'--{name}', type=Path, required=True)
    args=parser.parse_args()
    args.out.mkdir()
    command=[sys.executable,'-B',str(COMPARE),'--pair',str(args.pair)]
    fast, slow = [args.optical_clips/name for name in ('fast.mkv','slow.mkv')]
    for role, log, clip in (('k80','K80.stderr',fast),('sheng','Sheng.stderr',slow)):
        command += [f'--{role}-log',str(args.v7_logs/log),f'--{role}-video',str(clip),
                    f'--{role}-rect','0','0','240','240']

    def invoke(extra=(), error=None, video=None):
        invocation=command.copy()
        if video is not None:
            invocation[invocation.index('--k80-video')+1]=str(video)
        child=subprocess.run(invocation+list(extra),capture_output=True,text=True,timeout=45)
        if error:
            assert child.returncode and error in child.stderr,child.stderr
            return child.stderr.strip()
        assert child.returncode==0,child.stderr
        result=json.loads(child.stdout)
        decision=result['comparison']
        assert not decision['capture_timebase_calibrated'] and not decision['physical_acceptance_verified']
        assert decision['whole_panel_fps'] is None
        return result

    pts=invoke()
    assert pts['comparison']['ordered_advance_difference']==[80,80]
    assert pts['comparison']['time_source']=='video_pts'
    assert pts['K80']['interval']['max_directly_confirmable_advances_per_s_from_camera_samples']==20.0
    k80, sheng = args.out/'k80-clock.json', args.out/'sheng-clock.json'
    a,b = clock(fast,Fraction(5,4),10_000_000), clock(slow,Fraction(1),10_000_000)
    for path, data in ((k80,a),(sheng,b)):
        path.write_text(json.dumps(data,indent=2)+'\n')
    arguments=['--k80-clock',str(k80),'--sheng-clock',str(sheng)]
    calibrated=invoke(arguments)
    assert calibrated['comparison']['time_source']=='external_capture_clock'
    assert calibrated['K80']['interval']['confirmed_advances']==126
    assert calibrated['Sheng']['interval']['confirmed_advances']==79
    assert calibrated['comparison']['ordered_advance_difference']==[45,51]
    assert calibrated['K80']['same_frame_optical_and_Metal']['reported_span_comparison']==dict(
        optical_first_to_last_ms=7875,metal_reported_first_to_last_ms=6300)
    assert calibrated['K80']['capture_clock']['timestamp_uncertainty_ns']==10_000_000
    assert calibrated['Sheng']['capture_clock']['exact_video_digest_and_pts_verified']
    assert not calibrated['K80']['capture_clock']['independent_clock_origin_verified']
    assert calibrated['K80']['interval']['max_directly_confirmable_advances_per_s_from_camera_samples']==16.0
    rejected=dict(single_source=invoke(arguments[:2],'Specify both capture clock archives'),
                  wrong_clip=invoke(['--k80-clock',str(sheng),'--sheng-clock',str(sheng)],'video digest differs'))

    slow_motion=args.out/'fast-retimed-4x.mkv'
    subprocess.run(['ffmpeg','-v','error','-nostdin','-n','-i',str(fast),'-an',
                    '-vf','setpts=4*PTS','-fps_mode','passthrough','-c:v','ffv1',str(slow_motion)],
                   timeout=30,check=True)
    retimed_clock=args.out/'retimed-clock.json'
    retimed_clock.write_text(json.dumps(clock(slow_motion,Fraction(1,4),0))+'\n')
    zero_uncertainty=args.out/'sheng-clock-zero-uncertainty.json'
    zero_uncertainty.write_text(json.dumps(clock(slow,Fraction(1),0))+'\n')
    retimed=invoke(['--k80-clock',str(retimed_clock),'--sheng-clock',str(zero_uncertainty)],video=slow_motion)
    assert retimed['comparison']['ordered_advance_difference']==pts['comparison']['ordered_advance_difference']
    rejected['retimed_without_clock']=invoke(error='at most 30 seconds',video=slow_motion)

    api=runpy.run_path(str(COMPARE))
    _, base, encoded=stream(fast)
    stamps=[value*base for value in encoded]
    damaged = json.loads(json.dumps(a))

    def deny(data, error):
        try:
            api['capture_clock'](json.dumps(data).encode(),a['video_sha256'],stamps)
        except ValueError as fault:
            assert error in str(fault),fault
            return str(fault)
        raise AssertionError(f'Malformed capture archive accepted: {error}')

    damaged['frames'][12][0]+=1
    rejected['mismatched_pts']=deny(damaged,'does not match the video PTS')
    damaged['frames'][12][0]-=1
    damaged['frames'][12][1]=damaged['frames'][11][1]
    rejected['duplicate_clock']=deny(damaged,'must increase')
    damaged['frames'].pop()
    rejected['missing_sample']=deny(damaged,'does not cover')

    sample=[(Fraction(n,240),1+n//2) for n in range(2401)]
    ideal=api['bounds']([t for t,_ in sample],sample,[],Fraction(500_000,10**9),'capture')
    assert ideal['confirmed_advances']<=960<=ideal['ordered_possible_advances']
    assert ideal['in_window_matched_samples']>1900

    track, base, old=stream(args.archived_camera)
    old_span=Fraction(old[-1]-old[0])*base
    measured=dict(path=str(args.archived_camera.resolve()),sha256=digest(args.archived_camera),
                  samples=len(old),encoded_nominal_fps=track['r_frame_rate'],
                  encoded_pts_samples_per_second=float((len(old)-1)/old_span),mode_ceiling_unknown=True)
    assert measured['samples']==90 and 28<measured['encoded_pts_samples_per_second']<32
    result=dict(passed=True,legacy_pts=pts,external_clock=calibrated,retimed=retimed,synthetic_clocks=True,
                ideal_120fps_bounds=ideal,rejected=rejected,historical_camera_archive=measured,
                original_command=command,clock_command=command+arguments,physical_screen_fps=None,phone_access=False)
    (args.out/'result.json').write_text(json.dumps(result,indent=2)+'\n')
    print('PASS capture clock binding, conservative timing error, 120 fps sampling model and previous USB camera cadence')


if __name__=='__main__':
    main()
