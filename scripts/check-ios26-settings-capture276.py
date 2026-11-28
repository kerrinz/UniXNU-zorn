#!/usr/bin/env python3
"""Actual276 postprocessor:independent UI phases,missing raw and final JSON."""
import argparse,hashlib,json,struct,tempfile,zlib
from pathlib import Path
from zorn_ios26_menu276_capture import finish_capture
from zorn_ios26_menu275_capture import finish_capture as previous

def main():
    p=argparse.ArgumentParser(description=__doc__);p.add_argument('--fixture',type=Path,required=True);p.add_argument('--page',type=Path,required=True);p.add_argument('--tag',required=True);p.add_argument('--program-tag',required=True);p.add_argument('--out',type=Path,required=True);a=p.parse_args();a.out.mkdir(parents=True,exist_ok=False);raw=a.fixture.read_bytes();scope='HOST-ONLY-explicit276-fixture';checks=[]
    def run(data,*,code=0,errors=(),changed_run=None):
        with tempfile.TemporaryDirectory() as temp:
            out=Path(temp)
            if data is not None:(out/'cdc.raw').write_bytes(data)
            (out/'before-log.bin').write_bytes(bytes(4096));(out/'after-log.bin').write_bytes(a.page.read_bytes());r=dict(scope=scope,boot_attempts=1,fastboot_returned_success=True,recovery_identity_after=dict(family='TWRP'));r.update(changed_run or {});(out/'run.json').write_text(json.dumps(r))
            v=finish_capture(out,tag=a.tag,program_tag=a.program_tag,scope=scope,runner_exit=code,transport_errors=errors,port='HOST-FIXTURE-NO-USB');loaded=json.loads((out/'cdc-capture.json').read_text());assert loaded==v and all(type(k) is str for k in v);assert (out/'cdc.raw').exists()==(data is not None);return v
    r=run(raw);assert r['verified'] and r['synthetic_settings_dispatch_returned276_with_recovery_observed'] and r['serial_roi270_with_recovery_observed'] and not r['full_GPU_qualification'];checks.append('actual postprocessor saves image/journal/final JSON with string keys;all scene-call grades remain nonvisual')
    for label,kw in [('runner',dict(code=1)),('read-error',dict(errors=['explicit transport error'])),('scope',dict(changed_run=dict(scope='foreign'))),('two-boots',dict(changed_run=dict(boot_attempts=2))),('no-fastboot',dict(changed_run=dict(fastboot_returned_success=False))),('unknown-recovery',dict(changed_run=dict(recovery_identity_after=dict(family='unknown'))))]:
        r=run(raw,**kw);assert not r['verified'] and not r['synthetic_settings_dispatch_returned276_with_recovery_observed'] and not r['serial_roi270_with_recovery_observed'];checks.append(label+' refuses Recovery-associated grades')
    r=run(None);assert not r['verified'] and not r['raw_wire_readable'] and r['bytes']==0 and any('CDC raw unavailable' in e for e in r['errors']);checks.append('missing raw becomes explicit failed JSON,no invented raw file,no exception after Recovery')
    with tempfile.TemporaryDirectory() as temp:
        try:previous(Path(temp),tag=a.tag,program_tag=a.program_tag,scope=scope,runner_exit=0)
        except FileNotFoundError:pass
        else:raise AssertionError('old missing-file failure not reproduced')
    checks.append('unchanged actual275 source reproduces missing-raw FileNotFoundError')
    at=raw.index(b'K80UI276')
    assert not run(raw[:at+671])['verified'];checks.append('partial672byteUI fails transport')
    def changed(fields):
        q=bytearray(raw)
        for i,n in fields.items():struct.pack_into('<I',q,at+24+i*4,n)
        struct.pack_into('<I',q,at+664,zlib.crc32(q[at:at+664]));return run(bytes(q))
    def skip_scroll(fields):
        for i,n in enumerate([1,0,0,0,0,0,0xffffffff,0,16384,24576,12288,0,1000,3000,0,0]):fields[128+i]=n
        for i in range(144,160):fields[i]=0
    def skip_app(fields):
        for i,n in enumerate([1,0,0,0,0,0xffffffff,0,28330,3938,5000,100,7000,0,0,0,0]):fields[96+i]=n
        for i in range(112,128):fields[i]=0
    fields={0:7,64:3,67:7,70:0};skip_app(fields);skip_scroll(fields);r=changed(fields);assert r['verified'] and r['synthetic_menu_dispatch_returned276_with_recovery_observed'] and not r['synthetic_dismiss_dispatch_returned276_with_recovery_observed'] and not r['synthetic_settings_dispatch_returned276_with_recovery_observed'] and r['serial_roi270_with_recovery_observed'];checks.append('failed outside tap preserves menu-call/ROI grades')
    fields={0:7,96:3,99:7,102:0,109:171720};skip_scroll(fields);r=changed(fields);assert r['verified'] and r['synthetic_dismiss_dispatch_returned276_with_recovery_observed'] and not r['synthetic_settings_dispatch_returned276_with_recovery_observed'] and r['serial_roi270_with_recovery_observed'];checks.append('failed app tap preserves prior dismiss/ROI grades')
    r=changed({0:7,128:3,130:1,131:1,132:7,135:0});assert r['verified'] and r['synthetic_dismiss_dispatch_returned276_with_recovery_observed'] and not r['synthetic_settings_dispatch_returned276_with_recovery_observed'] and r['serial_roi270_with_recovery_observed'];checks.append('failed scroll preserves earlier stages/ROI grades')
    r=run(b'');assert not r['verified'] and r['raw_wire_readable'];checks.append('empty existing raw distinct from missing raw')
    r=run(raw.replace(a.tag.encode(),b'0'*32));assert not r['verified'];checks.append('foreign normal boot identity rejected')
    pin=lambda q:dict(path=str(q.resolve()),sha256=hashlib.sha256(q.read_bytes()).hexdigest());(a.out/'result.json').write_text(json.dumps(dict(passed=True,checks=checks,source=pin(Path(__file__).with_name('zorn_ios26_menu276_capture.py')),previous_source=pin(Path(__file__).with_name('zorn_ios26_menu275_capture.py')),test_tool=pin(Path(__file__)),explicit_synthetic_fixtures=[pin(a.fixture),pin(a.page)],postprocessing_includes_real_final_JSON_write=True,missing_raw_regression_reproduced_and_fixed=True,phone_access=False,new_boot_or_retry=False,hardware_qualified=False),indent=2)+'\n');print('PASS276 actual postprocessor through finalJSON,',len(checks),'controls including old missing-raw failure/new explicit failed receipt;no phone')
if __name__=='__main__':main()
