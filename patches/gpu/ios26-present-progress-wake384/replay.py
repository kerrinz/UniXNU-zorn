#!/usr/bin/env python3
"""Replay the fixed v383 native link with presenter retirement notifications."""
import argparse
from concurrent.futures import ThreadPoolExecutor
import hashlib
import importlib.util
import json
from pathlib import Path
import shutil
import struct
import subprocess
import sys
import uuid
from types import SimpleNamespace

sys.dont_write_bytecode = True
parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('project', type=Path)
options = parser.parse_args()
project = options.project.resolve()
live_te = 1
repo = project / 'UniXNU-zorn'
evidence = json.loads((repo/'docs/evidence/k80-gpu-v383-panel-sampling-offline-2026-11-20.json').read_text())
parent = Path(evidence['replay']['path']).parent
previous = Path(evidence['package_manifest']['path']).parent
source = parent/'source'
oldtag = evidence['boot_tag']
tag = uuid.uuid4().hex
home = parent.parent / f'k80-gpu-v384-present-wake-one-te-{tag}'
root = home / 'release/ios-26.6.2-23G90/zorn_ios26'
staged_source = home / 'source'
parent_context = parent / 'platform-source348'
staged_context = home / 'platform-source348'
objects = home / 'objects'
objects.mkdir(parents=True)
root.mkdir(parents=True)
shutil.copyfile(__file__, home / 'replay.py')
subprocess.run(['/bin/cp','-cR',source,staged_source],check=True)
subprocess.run(['/bin/cp','-cR',parent_context,staged_context],check=True)
delta=repo/'patches/gpu/ios26-present-progress-wake384/candidate.patch'
subprocess.run(['git','apply','--check','--whitespace=error',delta],cwd=staged_source,check=True)
subprocess.run(['git','apply',delta],cwd=staged_source,check=True)

def sha(path):
    with Path(path).open('rb') as stream:
        return hashlib.file_digest(stream,'sha256').hexdigest()

def save(path,value):
    Path(path).write_text(json.dumps(value,indent=2,sort_keys=True)+'\n')

def replace(path,old,new,count):
    data=path.read_text()
    if data.count(old)!=count:raise ValueError(f'trial identity occurrence count in {path}')
    path.write_text(data.replace(old,new))

def wire(value):
    return ','.join('0x'+value[i:i+2] for i in range(0,32,2))

for role in ('Record','Trial'):
    replace(staged_source/'record-identity'/f'ZornPlatform{role}Identity26.h',wire(oldtag),wire(tag),1)
replace(staged_source/'ZornUsbCdc26.c',oldtag[:12].upper(),tag[:12].upper(),1)
replace(staged_source/'ZornUfsOwner26.cpp',oldtag,tag,2)
receipt_path=previous/'kernel/native-inputs.json'
assert sha(receipt_path)==evidence['link_receipt']['sha256']
assert sha(previous/'package.manifest.json')==evidence['package_manifest']['sha256']
receipt=json.loads(receipt_path.read_text())
ledger={Path(name): digest for name,digest in receipt['link_objects'].items()}
assert len(ledger)==receipt['objects']==1400 and sha(previous/'kernel/kernel.macho')==receipt['kernel_sha256']
assert sha(parent/'verified-offline.json')==evidence['verify_result']['sha256']
verified_parent = json.loads((parent/'verified-offline.json').read_text())
assert verified_parent['boot_tag'] == oldtag and verified_parent['kernel_sha256'] == receipt['kernel_sha256']
assert Path(evidence['link_command']['path']) == parent/'link-command.json'
assert sha(parent/'link-command.json') == evidence['link_command']['sha256']
display_headers = {
    'ZornDpuAutoRefreshTransfer340.h', 'ZornK80AutorefreshPeriod347.h',
    'ZornScanoutLive348.h', 'ZornGopLiveSession348.h',
}
display_consumers = {}
present_consumers = set()
selected=[]
header_consumers={}
for path,digest in ledger.items():
    assert sha(path)==digest, path
    dependency=path.with_suffix('.d')
    template=path.with_name(path.name+'.command.json')
    if not dependency.is_file() or not template.is_file():
        assert path.parent.name != 'components' and path.parent != parent/'objects', path
        continue
    deps=dependency.read_text()
    aliases={word for word in deps.split() if word.endswith('/direct-runtime/ZornGen7DirectSubmit26.h')}
    changed = {Path(word).name for word in deps.split()} & display_headers
    if changed:
        display_consumers[path] = changed
    if any(Path(word).name == 'ZornPresenterScope298.h' for word in deps.split()):
        present_consumers.add(path)
    if aliases:
        header_consumers[path]=aliases
    if path.parent!=parent/'objects':
        if aliases or changed:
            selected.append(path)
        continue
    recipe=json.loads(template.read_text())['arguments']
    overlays=[Path(recipe[i+1]).read_text() for i, option in enumerate(recipe[:-1]) if option=='-ivfsoverlay']
    if aliases or changed or any(str(folder) in value for value in (deps,*recipe,*overlays)
           for folder in (source,parent_context)):
        selected.append(path)
assert len(header_consumers)==6 and all(path in selected for path in header_consumers)
assert len(selected)==45 and any(x.name.endswith('-ZornGen7DirectSubmit26.cpo') for x in selected),len(selected)
assert display_consumers and display_consumers.keys() <= set(selected)
scene = [path for path in selected if 'ZornUiSceneService269' in path.name]
assert len(scene) == 1 and display_consumers[scene[0]] == display_headers
rows = [path for path in selected if 'MiniIOMobileFramebuffer' in path.name]
assert len(rows) == 1 and 'ZornGopLiveSession348.h' in display_consumers[rows[0]]
assert present_consumers == set(rows)
print(home,flush=True)
module=importlib.util.spec_from_file_location('build_release',repo/'scripts/build-ios26-release.py')
release=importlib.util.module_from_spec(module)
module.loader.exec_module(release)

def rewrite(text):
    return str(text).replace(str(source),str(staged_source)).replace(str(parent_context),str(staged_context))

def compile_object(path):
    template=path.with_name(path.name+'.command.json')
    data=json.loads(template.read_text())
    args=[rewrite(arg) for arg in data['arguments']]
    dest=objects/path.name
    release.new_output_paths(args,dest)
    for index,flag in enumerate(args[:-1]):
        if flag=='-ivfsoverlay':
            original_overlay=Path(args[index+1])
            overlay=objects/f'{dest.name}.{index}.vfs.json'
            overlay.write_text(rewrite(original_overlay.read_text()))
            args[index+1]=str(overlay)
    if path in header_consumers:
        aliases={rewrite(item) for item in header_consumers[path]}
        canonical=staged_source/'direct-runtime/ZornGen7DirectSubmit26.h'
        mapping=objects/f'{dest.name}.submit-header.vfs.json'
        save(mapping, {'version':0,'case-sensitive':True,'use-external-names':True,
            'roots':[{'type':'file','name':item,'external-contents':str(canonical)}
                     for item in sorted(aliases) if item!=str(canonical)]})
        args.extend(['-ivfsoverlay',str(mapping)])
    if path == scene[0]:
        assert f'-DZORN_SCANOUT_TEST_TE={live_te}' in args
    for index,arg in enumerate(args[:-1]):
        if arg in ('-o','-MF','-MJ'):
            assert Path(args[index+1]).is_relative_to(objects), args[index+1]
    command_record=dest.with_name(dest.name+'.command.json')
    save(command_record,{'arguments':args,'cwd':rewrite(data['cwd']),'prior_recipe':str(template),'prior_recipe_sha256':sha(template)})
    release.checked(args,cwd=rewrite(data['cwd']),log=dest.with_suffix('.log'))
    assert dest.is_file()
    return dest

with ThreadPoolExecutor(max_workers=5) as pool:
    fresh=dict(zip(selected,pool.map(compile_object,selected),strict=True))
for old in header_consumers:
    dependency=fresh[old].with_suffix('.d')
    resolved={word for word in dependency.read_text().split() if word.endswith('/direct-runtime/ZornGen7DirectSubmit26.h')}
    assert resolved=={str(staged_source/'direct-runtime/ZornGen7DirectSubmit26.h')}, (old,resolved)
for old, headers in display_consumers.items():
    resolved = {Path(word) for word in fresh[old].with_suffix('.d').read_text().split()
                if Path(word).name in headers}
    assert resolved == {staged_source / name for name in headers}, (old, resolved)
new_header = staged_source / 'ZornEarlyDsiTiming381.h'
new_consumers = {new.name for new in fresh.values() if str(new_header) in new.with_suffix('.d').read_text().split()}
assert len(new_consumers) == 2 and {name.split('-', 1)[1].rsplit('.', 1)[0] for name in new_consumers} == {
    'ZornGen7DarwinBoardOwner', 'ZornUfsOwner26',
}
cache_header = staged_source/'ZornPanelSampling383.h'
cache_users = {new for new in fresh.values() if str(cache_header) in new.with_suffix('.d').read_text().split()}
assert cache_users == {fresh[rows[0]]}
wake_header = staged_source/'ZornGen7PresentWake384.h'
wake_users = {new for new in fresh.values() if str(wake_header) in new.with_suffix('.d').read_text().split()}
assert len(wake_users) == 2
assert fresh[rows[0]] in wake_users and any('ZornGen7HostRing26' in p.name for p in wake_users)
source_files=('MiniIOMobileFramebuffer.cpp','ZornGen7HostRing26.cpp','ZornGen7PresentWake384.h','ZornPresenterScope298.h',
              'record-identity/ZornPlatformRecordIdentity26.h','record-identity/ZornPlatformTrialIdentity26.h',
              'ZornUsbCdc26.c','ZornUfsOwner26.cpp')
save(home/'inputs.json',{'boot_tag':tag,'previous_boot_tag':oldtag,'release_parent_manifest':str(previous/'package.manifest.json'),
    'release_parent_manifest_sha256':sha(previous/'package.manifest.json'),'candidate_patch_sha256':sha(delta),'parent_native_receipt_sha256':sha(receipt_path),
    'changed_sources':{name:{'before':sha(source/name) if (source/name).is_file() else None,'after':sha(staged_source/name)} for name in source_files},
     'unified_submit_header_consumers':{str(fresh[old]):sorted(aliases) for old,aliases in header_consumers.items()},
    'live_te':live_te,'live_te_compile_recipe':str(fresh[scene[0]])+'.command.json',
    'early_dsi_header_consumers':sorted(new_consumers),
    'panel_sampling_compile_recipe':str(fresh[rows[0]])+'.command.json',
    'present_wake_header_consumers':sorted(str(p) for p in wake_users),
    'display_header_consumers':{str(fresh[old]):sorted(headers) for old,headers in display_consumers.items()},
    'recompiled':{str(new):sha(new) for new in fresh.values()},'device_ready':False})
kernel=root/'kernel/kernel.macho'
kernel.parent.mkdir()
args=json.loads((parent/'link-command.json').read_text())
idx=args.index('-filelist')+1
old_list=[Path(line) for line in Path(args[idx]).read_text().splitlines()]
old_direct=[Path(arg) for arg in args if Path(arg) in ledger]
assert len(old_list)+len(old_direct)==len(ledger) and set(old_list+old_direct)==ledger.keys()
new_list=home/'link.filelist'
new_list.write_text(''.join(f'{fresh.get(old,old)}\n' for old in old_list))
args=[str(fresh.get(Path(arg),arg)) for arg in args]
args[idx]=str(new_list)
args[args.index('-o')+1]=str(kernel)
args=[f'-Wl,-map,{home}/kernel.map' if arg.startswith('-Wl,-map,') else arg for arg in args]
save(home/'link-command.json',args)
release.checked(args,cwd=home,log=home/'link.log')
with kernel.open('rb') as stream:
    assert struct.unpack('<IIII',stream.read(16))==(0xfeedfacf,0x100000c,0xc0000002,2)
assert not subprocess.check_output(['xcrun','nm','-u',kernel]).strip()
kernel_receipt=root/'kernel/native-inputs.json'
save(kernel_receipt,{'kernel_sha256':sha(kernel),'compile_level':'incremental','cpu_page_bytes':16384,'profile':'ios-26.6.2-23G90',
    'objects':len(ledger),'recompiled':len(fresh),'retained':len(ledger)-len(fresh),'undefined_symbols':0,
    'inputs_sha256':sha(home/'inputs.json'),'link_objects':{str(fresh.get(p,p)):sha(fresh[p]) if p in fresh else h for p,h in ledger.items()},
    'device_ready':False})
release.pack(project,root,project/'uefi-zorn')
sys.path.insert(0,str(project/'UniXNU-upstream-630b85a307f1/scripts'))
from unixnu import pipeline
context=SimpleNamespace(work=root,name='zorn',config_name='zorn_ios26_defconfig',board={})
files=pipeline.outputs(context)
package=pipeline.write_manifest(context,{},[delta],files)
pipeline.verify(context,files,package)
proto={'boot_tag':tag,'artifact':str(package),'package_sha256':sha(package),'input_manifest':str(home/'inputs.json'),
    'link_receipt':str(kernel_receipt),'source':str(staged_source),'kernel_sha256':sha(kernel),
    'compile_objects':len(fresh),'total_link_objects':len(ledger),'device_ready':False}
save(home/'verified-offline.json',proto)
print(json.dumps(proto))
