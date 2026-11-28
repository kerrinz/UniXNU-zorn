#!/usr/bin/env python3
"""Source276 packet plus retagged actual275 transport/desktop;not Settings evidence."""
import argparse,hashlib,json,struct,subprocess,zlib
from pathlib import Path
from inspect_ios26_ui_menu275 import split_menu as split_parent
from inspect_ios26_ui_menu276 import inspect_progress
from inspect_ios26_ui_roi270 import split_roi

def main():
    p=argparse.ArgumentParser(description=__doc__);p.add_argument('--wire',type=Path,required=True);p.add_argument('--parent-tag',required=True);p.add_argument('--tag',required=True);p.add_argument('--program-tag',required=True);p.add_argument('--source',type=Path,required=True);p.add_argument('--out',type=Path,required=True);a=p.parse_args();a.out.mkdir(parents=True,exist_ok=False)
    def progress(frame,fence,sid,calls):return [7,frame,fence,fence,fence,sid,0,0,0,0,129,1,0,calls,10,10]
    v=[6,0,1023,2,1,17,17,0,0,1020,16384,32112,8192,16,1,0,0,4,4,0,1,0,1600,28330,3938,4,400,30000,70000,0,151020,154620]+progress(259,262,292,4338)+progress(265,268,299,4400)+[0,1,1,0,1,0,100,16384,24576,8000,100,10000,154620,164720,1,0]+progress(270,273,305,4450)+[0,1,1,0,1,0,100,28330,3938,5000,100,7000,164720,181820,1,0]+progress(275,278,310,4500)+[0,1,17,17,0,1,0,1020,16384,24576,12288,1,1000,3000,181820,184840]+progress(280,283,315,4600);assert len(v)==160
    cpp=a.out/'actual-packet.cpp';exe=a.out/'packet';cpp.write_text('#include "ZornUiMenuWire276.h"\n#include <cassert>\n#include <cstdio>\nint main(){const uint32_t v[160]={'+','.join(map(str,v))+'};const uint8_t tag[16]={'+','.join(map(str,bytes.fromhex(a.tag)))+'};char p[672];assert(ZornUiMenuWire276::packet(p,sizeof(p),v,tag)==672);assert(fwrite(p,1,672,stdout)==672);}\n');args=['xcrun','clang++','-std=c++17','-I'+str(a.source),str(cpp),'-o',str(exe)];r=subprocess.run(args,capture_output=True);assert not r.returncode,r.stderr.decode();r=subprocess.run([str(exe)],capture_output=True);assert not r.returncode and len(r.stdout)==672;packet=r.stdout;(a.out/'SYNTHETIC-source276-packet.bin').write_bytes(packet)
    raw=a.wire.read_bytes();stripped,old,_=split_parent(raw,a.parent_tag);assert len(old)==1;normal,_,roi=split_roi(stripped,a.parent_tag);assert roi['complete'];normal=normal.replace(a.parent_tag.encode(),a.tag.encode());at=0;images=[]
    while at<len(raw):
        tail=raw[at:]
        if tail.startswith(b'K80SH270'):
            n=struct.unpack_from('<I',tail,28)[0];q=bytearray(tail[:68+n]);q[8:24]=bytes.fromhex(a.tag);struct.pack_into('<I',q,64,zlib.crc32(q[:64]));images.append(bytes(q));at+=68+n
        elif tail.startswith(b'K80UI275'):at+=416
        else:at=raw.index(b'\r\n',at)+2
    image=b''.join(images);fixture=normal+packet+image;r=inspect_progress(fixture,a.tag,a.program_tag);assert r['transport_frames_valid'] and r['kernel_known_task_complete266'] and r['synthetic_menu_dispatch_returned276'] and r['synthetic_dismiss_dispatch_returned276'] and r['synthetic_settings_dispatch_returned276'] and r['serial_roi270']['complete'] and r['wire_nonterminal_frames276']==38 and not r['full_GPU_qualification'];ui=r['synthetic_menu276'];assert ui['source_surface_fence_advanced_after_app'] and ui['source_surface_fence_advanced_after_scroll']
    refused=[]
    def reject(label,data):
        try:inspect_progress(data,a.tag,a.program_tag)
        except ValueError:refused.append(label)
        else:raise AssertionError(label)
    reject('oldUI275',raw);reject('repeatedUI276',fixture+packet)
    for label,offset,value,fix in [('boot',8,1,False),('CRC',24,1,False),('schema',668,1,False),('menu-reports',24+25*4,4,True),('snapshot-availability',24+32*4,8,True),('menu-coordinate',24+23*4,1,True),('dismiss-coordinate',24+71*4,1,True),('dismiss-selection',24+78*4,2,True),('dismiss-reserved',24+79*4,1,True),('app-coordinate',24+103*4,1,True),('app-selection',24+110*4,2,True),('app-reserved',24+111*4,1,True),('app-without-dismiss',24+64*4,1,True),('scroll-without-app',24+96*4,1,True),('scroll-polls',24+129*4,8,True),('scroll-attempts',24+130*4,32,True),('scroll-coordinate',24+136*4,1,True),('scroll-selection',24+139*4,2,True),('scroll-ready',24+140*4,1,True),('scroll-budget',24+141*4,1,True),('post-scroll-availability',24+144*4,8,True)]:
        q=bytearray(packet);q[offset]^=value
        if fix:struct.pack_into('<I',q,664,zlib.crc32(q[:664]))
        reject(label,normal+q+image)
    for n in [1,7,8,24,663,664,671]:assert not inspect_progress(normal+packet[:n],a.tag,a.program_tag)['transport_frames_valid']
    def changed(fields):
        q=bytearray(packet)
        for i,n in fields.items():struct.pack_into('<I',q,24+i*4,n)
        struct.pack_into('<I',q,664,zlib.crc32(q[:664]));return inspect_progress(normal+q+image,a.tag,a.program_tag)
    def skip_app(fields):
        for i,x in enumerate([1,0,0,0,0,0xffffffff,0,28330,3938,5000,100,7000,0,0,0,0]):fields[96+i]=x
        for i in range(112,128):fields[i]=0
    def skip_scroll(fields):
        for i,x in enumerate([1,0,0,0,0,0,0xffffffff,0,16384,24576,12288,0,1000,3000,0,0]):fields[128+i]=x
        for i in range(144,160):fields[i]=0
    fields={0:7,64:3,67:7,70:0};skip_app(fields);skip_scroll(fields);bad=changed(fields);assert bad['transport_frames_valid'] and bad['synthetic_menu_dispatch_returned276'] and not bad['synthetic_dismiss_dispatch_returned276'] and not bad['synthetic_settings_dispatch_returned276'] and bad['serial_roi270']['complete']
    fields={0:7,96:3,99:7,102:0,109:171720};skip_scroll(fields);bad=changed(fields);assert bad['transport_frames_valid'] and bad['synthetic_dismiss_dispatch_returned276'] and not bad['synthetic_settings_dispatch_returned276'] and bad['serial_roi270']['complete']
    bad=changed({0:7,128:3,130:1,131:1,132:7,135:0});assert bad['transport_frames_valid'] and bad['synthetic_dismiss_dispatch_returned276'] and not bad['synthetic_settings_dispatch_returned276'] and bad['serial_roi270']['complete']
    fields={}
    for offset in [48,80,112,144]:
        for i,n in enumerate([259,262,262,262]):fields[offset+1+i]=n
    flat=changed(fields);assert not flat['synthetic_menu276']['source_surface_fence_advanced'] and not flat['synthetic_menu276']['backend_failure_observed'] and not flat['Settings_navigation_functionally_qualified']
    loss=changed({150:1});assert loss['transport_frames_valid'] and loss['synthetic_menu276']['CF_diagnostic_loss_observed']
    error=changed({151:1,152:170,153:0xe00002bd});assert error['transport_frames_valid'] and error['synthetic_menu276']['backend_failure_observed']
    f=a.out/'SYNTHETIC-retagged275-wire-plus-settings276.bin';f.write_bytes(fixture);pin=lambda p:dict(path=str(p.resolve()),sha256=hashlib.sha256(p.read_bytes()).hexdigest());(a.out/'result.json').write_text(json.dumps(dict(passed=True,test_tool=pin(Path(__file__)),fixture=pin(f),parent_actual_wire=pin(a.wire),actual_wire_header=pin(a.source/'ZornUiMenuWire276.h'),decoder=pin(Path(__file__).with_name('inspect_ios26_ui_menu276.py')),source_packet_code=pin(cpp),explicit_synthetic_five_snapshots_and_parent_desktop_image_not_Settings_scroll=True,old275_packet_removed_not_reinterpreted=True,refused=refused,partial_prefixes=7,dismiss_app_scroll_failure_grades_independent_of_ROI=True,CF_loss_error_flat_fence_not_automatically_hang=True,phone_access=False,hardware_qualified=False),indent=2)+'\n');print('PASS276 actual source672byte packet/five snapshots,',len(refused),'refusals/7partials;dismiss/app/scroll failures independent,CF/error/flat fence preserved;not actual Settings evidence')
if __name__=='__main__':main()
