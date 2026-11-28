"""Build video PLL reuse and every affected native clock-header consumer."""
import json
import re
from pathlib import Path
from iris_supply_integration import native_graph, overlays, effective, dependency_paths
from iris_clock_sources import stage_sources
from iris_clock_validation import check_pll


def verified_dependencies(command, headers, source_dir):
    mappings = overlays(command)
    inputs = []
    for logical in dependency_paths(command):
        selected = effective(logical, mappings)
        for name in {logical.name, selected.name} & headers:
            if selected.read_bytes() != (source_dir / name).read_bytes():
                raise ValueError(f'stale effective native header: {logical} -> {selected}')
        inputs.append(selected)
    return inputs


def add_iris_serial_reader(folder, command, mapping, pin):
    virtual = Path(command[command.index('-xc++') + 1])
    source = effective(virtual, mapping)
    text = source.read_text()
    progress = 'static unsigned zorn_gpu_progress_next201(void *cookie,char *line,unsigned cap,unsigned completedFrames){'
    end = '    return size;\n}\nstruct ZornSerialProvider265'
    late = '        return cadencePacket571(line, cap, completed);'
    for anchor in (progress, end, late):
        if text.count(anchor) != 1:
            raise ValueError(f'unexpected CDC text producer in {source}: {anchor}')
    text = text.replace(progress, '#include "IrisProbeSerial26.h"\n' + progress)
    text = text.replace(end, '    return IrisProbeSerial26::append(line, size, cap, zornSerialMux265.wire,\n'
        '        kZornPlatformRecordTrial, zorn26_iris_probe_snapshot());\n}\nstruct ZornSerialProvider265')
    text = text.replace(late, '        static IrisProbeSerial26::Late iris; // sole CDC consumer\n'
        '        return iris.next(line, cap, completed, kZornPlatformRecordTrial, cadencePacket571);')
    generated = folder / 'ZornUfsOwner26.cpp'
    generated.write_text(text)
    roots = [dict(type='file', name=str(path), **{'external-contents': str(generated)})
             for path in dict.fromkeys([virtual, source])]
    return roots, [pin(source), pin(generated)]


def compile_clocks(repo, out, link_path, components, previous, cxx_path, run, pin, video_ccf=False):
    folder=out/'clocks'
    spec,original,modified=stage_sources(repo,folder,pin)
    if video_ccf:
        from iris_ccf_sources import stage_ccf
        stage_ccf(repo,original,modified,pin)
        from iris_interface_sources import stage_interface
        stage_interface(repo,original,modified,pin)
        from iris_rcg_sources import stage_rcg
        stage_rcg(repo,original,modified,pin)
        from iris_divider_sources import stage_dividers
        stage_dividers(repo,original,modified,pin)
        from iris_branch_sources import stage_branches
        stage_branches(repo,original,modified,pin)
    host=check_pll(repo,folder,original,modified,run,pin)
    if video_ccf:
        from iris_ccf_validation import check_ccf
        check_ccf(repo,folder,original,modified,run,pin)
        from iris_interface_validation import check_interface
        check_interface(repo,folder,original,modified,run,pin)
        from iris_rcg_validation import check_rcg
        host['rcg']=check_rcg(repo,folder,original,modified,run,pin)
        from iris_divider_validation import check_dividers
        host['dividers']=check_dividers(repo,folder,original,modified,run,pin)
        from iris_branch_validation import check_branches
        host['branches']=check_branches(repo,folder,original,modified,run,pin)
        # The leaf-host suites deliberately isolate their existing VDD service
        # boundary. Add the actual supplied VDD headers only after those tests;
        # the separate MMCX suite exercises this concrete backend below.
        from iris_mmcx_sources import stage_mmcx
        mmcx_variants=stage_mmcx(repo,original,modified,pin)
        variants=json.loads((repo/'native/ios26-video/INTERFACE-SOURCES.json').read_text())['header_variants']
        variants.update(mmcx_variants)
        from iris_video_icc import stage_icc, check_icc
        variants.update(stage_icc(repo,original,modified,pin,run))
        host['icc']=check_icc(repo,folder,modified,pin,run)
    changed={name for name in [p.name for p in original.iterdir()]
             if (original/name).read_bytes()!=(modified/name).read_bytes()}
    # Changed headers can introduce transitive includes absent from the old
    # dependency file (e.g. MMCX -> native CCF -> branch declarations). Bind
    # every changed native header's real sibling aliases after byte validation,
    # not just the first newly spelled include. This does not change search
    # order or authorize unrelated files with matching basenames.
    introduced={name for name in changed if name.endswith('.h')}
    objects,recipes,dependencies,audit=native_graph(repo,folder,link_path,components,run,pin,
        sorted(changed),previous)
    replacements={};receipts=[]
    for obj in objects:
        paths=[Path(p) for p in dependencies[obj].read_text().replace('\\\n',' ').split()[1:]]
        users=[p for p in paths if p.name in changed]
        if not users:continue
        assert obj in recipes, obj
        recipe=recipes[obj];data=json.loads(recipe.read_text());cmd=list(data['arguments'])
        vfs=overlays(cmd);roots=[]
        for path in users:
            actual=effective(path,vfs)
            compatible=actual.read_bytes()==(original/path.name).read_bytes()
            if not compatible and video_ccf:
                compatible=pin(actual)['sha256'] in {p['sha256'] for p in variants.get(path.name,[])}
            assert compatible, f'changed native clock input: {actual}'
            for name in (path,actual):
                roots.append(dict(type='file',name=str(name),**{'external-contents':str(modified/path.name)}))
        introduced_inputs=[]
        if introduced:
            directories={p.parent for p in paths}|{effective(p,vfs).parent for p in paths}
            directories.update(Path(a).parent for a in cmd if a.endswith(('.cpp','.c')) and Path(a).is_absolute())
            for directory in sorted(directories):
                for name in sorted(introduced):
                    virtual=directory/name;actual=effective(virtual,vfs)
                    if not actual.is_file():continue
                    compatible=actual.read_bytes()==(original/name).read_bytes()
                    if not compatible and video_ccf:
                        compatible=pin(actual)['sha256'] in {p['sha256'] for p in variants.get(name,[])}
                    # A dependency directory may also contain obsolete siblings
                    # never selected by this translation unit. Leave them alone;
                    # the compiler's new dependency file below checks actual uses.
                    if not compatible:
                        continue
                    introduced_inputs.append(pin(actual))
                    for path in (virtual,actual):
                        roots.append(dict(type='file',name=str(path),**{'external-contents':str(modified/name)}))
        if video_ccf and Path(obj).name == '1230-ZornUfsOwner26.cpo':
            serial_roots, serial_inputs = add_iris_serial_reader(folder, cmd, vfs, pin)
            roots.extend(serial_roots)
            introduced_inputs.extend(serial_inputs)
        roots=list({entry['name']:entry for entry in roots}.values())
        target=folder/Path(obj).name
        overlay=target.with_suffix('.vfs.json')
        overlay.write_text(json.dumps(dict(version=0,roots=roots,**{'use-external-names':False}),indent=2)+'\n')
        cmd[cmd.index('-o')+1]=str(target)
        for i,arg in enumerate(cmd[:-1]):
            if arg=='-MF':cmd[i+1]=str(target.with_suffix('.d'))
        cmd+=['-ivfsoverlay',str(overlay),'-I',str(repo/'native/clock')]
        if video_ccf:cmd+=['-I',str(repo/'native/ios26-video')]
        result=run(cmd,Path(data['cwd']),target.with_suffix('.log'))
        result.update(recipe=pin(recipe),object=pin(target),overlay=pin(overlay))
        if introduced_inputs:result['introduced_header_inputs']=introduced_inputs
        inputs = verified_dependencies(cmd, introduced, modified)
        result['project_inputs']=[pin(p) for p in dict.fromkeys(inputs)
            if p.is_file() and str(p).startswith(str(repo.parent)+'/')]
        Path(str(target)+'.command.json').write_text(json.dumps(dict(arguments=cmd,cwd=data['cwd']),indent=2)+'\n')
        receipts.append(result);replacements[obj]=str(target)
    assert any('GmuPll1Prepare.cpo' in name for name in replacements)
    assert any('GmuPll1Rate.cpo' in name for name in replacements)
    # Actual uncached VIDEOCC configuration adapter; no fake runtime-PM/VDD.
    source=repo/'native/ios26-video/IrisPllConfiguration26.cpp'
    recipe=json.loads(cxx_path.read_text());cmd=list(recipe['arguments']);target=folder/'IrisPllConfiguration26.o'
    cmd[cmd.index('-xc++')+1]=str(source);cmd[cmd.index('-o')+1]=str(target)
    for i,arg in enumerate(cmd[:-1]):
        if arg=='-MF':cmd[i+1]=str(target.with_suffix('.d'))
    cmd[1:1]=['-I',str(modified)]
    result=run(cmd,Path(recipe['cwd']),target.with_suffix('.log'))
    result.update(recipe=pin(cxx_path),object=pin(target));receipts.append(result)
    (folder/'dependency-audit.json').write_text(json.dumps(audit,indent=2)+'\n')
    inputs=[pin(p) for p in [repo/'native/ios26-video/CLOCK-SOURCES.json',
        repo/'native/clock/LucidOleConfigure.h',repo/'native/clock/Test/pll-native.cpp',
        repo/'native/ios26-video/Test/pll-configuration.cpp',
        repo/'native/video/board/ZornVideoPllConfiguration.h',source,source.with_suffix('.h'),
        repo/'scripts/iris_clock_sources.py',repo/'scripts/iris_clock_validation.py',Path(__file__).resolve(),
        folder/'pll-host.json',folder/'dependency-audit.json',*original.iterdir(),*modified.iterdir()]]
    if video_ccf:
        inputs += [pin(repo/p) for p in ['native/ios26-video/CCF-SOURCES.json',
            'scripts/iris_ccf_sources.py','scripts/iris_ccf_validation.py','native/clock/Test/ccf-pll.cpp',
            'native/clock/Test/ccf-vdd.cpp']]
        inputs.append(pin(folder/'ccf-host.json'))
        inputs += [pin(repo/p) for p in ('native/ios26-video/ICC-SOURCES.json',
            'native/ios26-video/IrisVideoBandwidth26.inc','native/ios26-video/iris33-native-icc.patch',
            'scripts/iris_video_icc.py','native/ios26-video/Test/icc-bandwidth.cpp')]
        inputs.append(pin(folder/'icc-host/result.json'))
        inputs += [pin(repo/p) for p in ['native/ios26-video/RCG-SOURCES.json',
            'scripts/iris_rcg_sources.py','scripts/iris_rcg_validation.py','native/clock/Test/video-rcg.cpp']]
        inputs += [pin(folder/'rcg-host'/name) for name in ('result.json','PublicRcgReference.h','PllTestRuntime.h')]
        inputs += [pin(repo/p) for p in ('scripts/iris_divider_sources.py','scripts/iris_divider_validation.py',
            'native/ios26-video/DIVIDER-SOURCES.json','native/clock/ZornNativeReadOnlyDividerSource.h',
            'native/clock/Test/video-divider.cpp')]
        inputs.append(pin(folder/'divider-host/result.json'))
        inputs += [pin(repo/p) for p in ('scripts/iris_branch_sources.py','scripts/iris_branch_validation.py',
            'native/ios26-video/BRANCH-SOURCES.json','native/clock/Test/video-branch.cpp')]
        inputs.append(pin(folder/'branch-host/result.json'))
    # Translate current (possibly supply-rebuilt) objects back to original link slots.
    reverse={new:old for old,new in previous.items()}
    replacements={reverse.get(old,old):new for old,new in replacements.items()}
    if video_ccf:
        # Every deferred supply/board object must now have a real compiled
        # replacement; a dependency-only artifact can never enter the link.
        for old,new in previous.items():
            if Path(new).parent.name=='supplies':
                assert old in replacements and Path(replacements[old]).is_file(),old
    extra=[str(target)]
    if video_ccf:
        # The actual rebuilt board recipe carries every native CCF header VFS
        # mapping. Merely -I'ing modified headers would lose sibling includes.
        board=[r for r in receipts if Path(r['object']['path']).name=='1374-ZornGen7DarwinBoardOwner.cpo']
        assert len(board)==1
        path=Path(board[0]['object']['path']+'.command.json')
        for name in ('IrisPllClock26','IrisVidcReset26'):
            data=json.loads(path.read_text());cmd=list(data['arguments'])
            source=repo/'native/ios26-video'/f'{name}.cpp';target=folder/f'{name}.o'
            cmd[cmd.index('-xc++')+1]=str(source);cmd[cmd.index('-o')+1]=str(target)
            for i,arg in enumerate(cmd[:-1]):
                if arg=='-MF':cmd[i+1]=str(target.with_suffix('.d'))
            result=run(cmd,Path(data['cwd']),target.with_suffix('.log'))
            result.update(recipe=pin(path),object=pin(target));receipts.append(result)
            used=verified_dependencies(cmd, introduced, modified)
            result['project_inputs']=[pin(p) for p in dict.fromkeys(used) if p.is_file() and str(p).startswith(str(repo.parent)+'/')]
            Path(str(target)+'.command.json').write_text(json.dumps(dict(arguments=cmd,cwd=data['cwd']),indent=2)+'\n')
            extra.append(str(target))
        # Same effective board recipe and complete CCF/ARC header overlays.
        data=json.loads(path.read_text());cmd=list(data['arguments'])
        source=repo/'native/clock/NativeOwnedVddSupply.cpp';target=folder/'NativeOwnedVddSupply.o'
        cmd[cmd.index('-xc++')+1]=str(source);cmd[cmd.index('-o')+1]=str(target)
        for i,arg in enumerate(cmd[:-1]):
            if arg=='-MF':cmd[i+1]=str(target.with_suffix('.d'))
        result=run(cmd,Path(data['cwd']),target.with_suffix('.log'))
        result.update(recipe=pin(path),object=pin(target));receipts.append(result)
        used=verified_dependencies(cmd, introduced, modified)
        result['project_inputs']=[pin(p) for p in dict.fromkeys(used) if p.is_file() and str(p).startswith(str(repo.parent)+'/')]
        Path(str(target)+'.command.json').write_text(json.dumps(dict(arguments=cmd,cwd=data['cwd']),indent=2)+'\n')
        extra.append(str(target))
        inputs += [pin(repo/p) for p in ('native/clock/NativeOwnedVddSupply.cpp','native/clock/NativeOwnedVddSupply.h',
            'native/ios26-video/MMCX-RAIL-SOURCES.json','scripts/iris_mmcx_sources.py')]
        inputs += [pin(p) for p in sorted((repo/'native/ios26-video').glob('IrisMmcxRail*.inc'))]
        inputs += [pin(repo/'native/ios26-video'/name) for name in ('IrisPllClock26.cpp','IrisPllClock26.h',
            'IrisPllClocksMethods26.inc','IrisPllClocksStorage26.inc','IrisPllClocksOwner26.inc')]
        data=json.loads(path.read_text());cmd=list(data['arguments'])
        source=repo/'native/ios26-video/IrisRcgClock26.cpp';target=folder/'IrisRcgClock26.o'
        cmd[cmd.index('-xc++')+1]=str(source);cmd[cmd.index('-o')+1]=str(target)
        for i,arg in enumerate(cmd[:-1]):
            if arg=='-MF':cmd[i+1]=str(target.with_suffix('.d'))
        result=run(cmd,Path(data['cwd']),target.with_suffix('.log'))
        result.update(recipe=pin(path),object=pin(target));receipts.append(result)
        used=verified_dependencies(cmd, introduced, modified)
        result['project_inputs']=[pin(p) for p in dict.fromkeys(used) if p.is_file() and str(p).startswith(str(repo.parent)+'/')]
        Path(str(target)+'.command.json').write_text(json.dumps(dict(arguments=cmd,cwd=data['cwd']),indent=2)+'\n')
        extra.append(str(target))
        inputs += [pin(p) for p in sorted((repo/'native/ios26-video').glob('IrisRcgClock*'))]
        data=json.loads(path.read_text());cmd=list(data['arguments'])
        source=repo/'native/ios26-video/IrisDividerClock26.cpp';target=folder/'IrisDividerClock26.o'
        cmd[cmd.index('-xc++')+1]=str(source);cmd[cmd.index('-o')+1]=str(target)
        for i,arg in enumerate(cmd[:-1]):
            if arg=='-MF':cmd[i+1]=str(target.with_suffix('.d'))
        result=run(cmd,Path(data['cwd']),target.with_suffix('.log'))
        result.update(recipe=pin(path),object=pin(target));receipts.append(result)
        used=verified_dependencies(cmd, introduced, modified)
        result['project_inputs']=[pin(p) for p in dict.fromkeys(used) if p.is_file() and str(p).startswith(str(repo.parent)+'/')]
        Path(str(target)+'.command.json').write_text(json.dumps(dict(arguments=cmd,cwd=data['cwd']),indent=2)+'\n')
        extra.append(str(target))
        inputs += [pin(p) for p in sorted((repo/'native/ios26-video').glob('IrisDividerClock*'))]
        data=json.loads(path.read_text());cmd=list(data['arguments'])
        source=repo/'native/ios26-video/IrisBranchClock26.cpp';target=folder/'IrisBranchClock26.o'
        cmd[cmd.index('-xc++')+1]=str(source);cmd[cmd.index('-o')+1]=str(target)
        for i,arg in enumerate(cmd[:-1]):
            if arg=='-MF':cmd[i+1]=str(target.with_suffix('.d'))
        result=run(cmd,Path(data['cwd']),target.with_suffix('.log'))
        result.update(recipe=pin(path),object=pin(target));receipts.append(result)
        used=verified_dependencies(cmd, introduced, modified)
        result['project_inputs']=[pin(p) for p in dict.fromkeys(used) if p.is_file() and str(p).startswith(str(repo.parent)+'/')]
        Path(str(target)+'.command.json').write_text(json.dumps(dict(arguments=cmd,cwd=data['cwd']),indent=2)+'\n')
        extra.append(str(target))
        inputs += [pin(p) for p in sorted((repo/'native/ios26-video').glob('IrisBranchClock*'))]
        from iris_pll_objects_validation import check_objects
        host['objects']=check_objects(repo,folder,path,run,pin)
        inputs += [pin(p) for p in (repo/'scripts/iris_pll_objects_validation.py',
            repo/'native/ios26-video/Test/pll-objects.cpp',repo/'native/ios26-video/Test/pll-owner.cpp',
            repo/'native/ios26-video/Test/resource-fixture.h',folder/'objects-host/result.json')]
        from iris_rcg_objects_validation import check_rcg_objects
        host['rcg_objects']=check_rcg_objects(repo,folder,path,run,pin)
        inputs += [pin(repo/p) for p in ('scripts/iris_rcg_objects_validation.py',
            'native/ios26-video/Test/rcg-objects.cpp','native/ios26-video/Test/rcg-owner.cpp')]
        inputs.append(pin(folder/'rcg-objects-host/result.json'))
        from iris_divider_objects_validation import check_divider_objects
        host['divider_objects']=check_divider_objects(repo,folder,path,run,pin)
        inputs += [pin(repo/p) for p in ('scripts/iris_divider_objects_validation.py','native/ios26-video/Test/divider-owner.cpp')]
        inputs.append(pin(folder/'divider-objects-host/result.json'))
        from iris_branch_objects_validation import check_branch_objects
        host['branch_objects']=check_branch_objects(repo,folder,path,run,pin)
        inputs += [pin(repo/p) for p in ('scripts/iris_branch_objects_validation.py','native/ios26-video/Test/branch-owner.cpp','native/ios26-video/Test/controller-clocks.cpp')]
        inputs.append(pin(folder/'branch-objects-host/result.json'))
        inputs += [pin(repo/'scripts/iris_interface_sources.py'),pin(repo/'native/ios26-video/INTERFACE-SOURCES.json')]
        inputs += [pin(repo/'scripts/iris_interface_validation.py'),pin(repo/'native/clock/Test/video-interface-branch.cpp'),
            pin(repo/'native/ios26-video/Test/interface-owner.cpp'),pin(folder/'interface-host/result.json')]
        inputs += [pin(p) for p in sorted((repo/'native/ios26-video').glob('IrisInterface*.inc'))]
        inputs += [pin(p) for p in sorted((repo/'native/ios26-video').glob('IrisControllerClockRoot*.inc'))]
        inputs += [pin(p) for p in sorted((repo/'native/ios26-video').glob('IrisClockProbe*.inc'))]
        from iris_clock_probe_validation import check_probe
        check_probe(repo,folder,run,pin)
        inputs += [pin(repo/'scripts/iris_clock_probe_validation.py'),
            pin(repo/'native/ios26-video/Test/clock-probe-owner.cpp'),pin(folder/'probe-host/result.json')]
        run(['python3',str(repo/'scripts/check-iris-mmcx-rail.py'),'--build',str(out),
            '--out',str(folder/'mmcx-host')],repo,folder/'mmcx-host.log')
        inputs += [pin(repo/p) for p in ('scripts/check-iris-mmcx-rail.py','native/clock/Test/mmcx-fixture.h',
            'native/clock/Test/mmcx-supply.cpp','native/ios26-video/Test/mmcx-owner-cases.inc')]
        inputs.append(pin(folder/'mmcx-host/result.json'))
    return replacements,receipts,inputs,extra,host
