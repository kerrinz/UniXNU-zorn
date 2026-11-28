"""Integrate Iris consumers into the exact linked board owner, with VFS inputs."""
import json
import os
from pathlib import Path


def overlays(command):
    mapping = {}
    for i, arg in enumerate(command):
        if arg != '-ivfsoverlay':
            continue
        data = json.loads(Path(command[i + 1]).read_text())
        for entry in data['roots']:
            if entry['type'] != 'file':
                raise ValueError('unsupported directory VFS mapping')
            mapping[os.path.normpath(entry['name'])] = Path(entry['external-contents'])
    return mapping


def effective(path, mapping):
    return mapping.get(os.path.normpath(str(path)), Path(path))


def dependency_paths(command):
    dep = Path(command[command.index('-MF') + 1])
    # The selected K80 native paths have no spaces or escaped path tokens.
    text = dep.read_text().replace('\\\n', ' ')
    return [Path(p) for p in text.split()[1:]]


def native_graph(repo, folder, link_path, components, run, pin, required_headers, overrides=None):
    overrides = overrides or {}
    link = json.loads(link_path.read_text())['arguments']
    objects = Path(link[link.index('-filelist') + 1]).read_text().splitlines()
    objects += [a for a in link if a.endswith(('.o', '.cpo'))]
    objects = [overrides.get(obj, obj) for obj in objects]
    recipes = {}
    for path in components.glob('*command.json'):
        data = json.loads(path.read_text()); args = data['arguments']
        if '-o' in args:
            recipes[args[args.index('-o') + 1]] = path
    for obj in objects:
        for path in (Path(obj + '.command.json'), Path(obj).with_suffix('.command.json')):
            if path.is_file():
                recipes[obj] = path
                break
        if obj not in recipes and (Path(obj).parent / 'build.json').is_file():
            path = Path(obj).parent / 'build.json'
            for command in json.loads(path.read_text()).get('commands', []):
                if not isinstance(command, list) or '-o' not in command or command[command.index('-o') + 1] != obj:
                    continue
                sources = [p for p in command if p.endswith(('.c', '.cpp', '.S'))]
                assert sources and all(Path(p).is_absolute() for p in sources)
                projected = folder / (Path(obj).name + '.dependency-recipe.json')
                projected.write_text(json.dumps(dict(arguments=command, cwd=str(repo), origin=pin(path)), indent=2) + '\n')
                recipes[obj] = projected
    # Base XNU objects use clang -MJ records rather than component recipes.
    # Inspect their real dependency files too; do not silently skip C++ users.
    base_dependencies = []
    dependencies = {}
    for obj in objects:
        data = json.loads(recipes[obj].read_text()) if obj in recipes else None
        command = data['arguments'] if data else []
        candidates = ([Path(command[command.index('-MF') + 1])] if '-MF' in command else [])
        candidates += [Path(obj).with_suffix(ext) for ext in ('.d', '.cpd')]
        dep = next((p for p in candidates if p.is_file()), None)
        if dep is None:
            assert data, f'missing dependency recipe: {obj}'
            cmd = list(command)
            if '-o' in cmd:
                i = cmd.index('-o'); del cmd[i:i + 2]
            if '-c' in cmd: cmd.remove('-c')
            dep = folder / (Path(obj).name + '.dependencies.d')
            cmd += ['-M', '-MF', str(dep)]
            run(cmd, Path(data['cwd']), dep.with_suffix('.log'))
        dependencies[obj] = dep
        if obj not in recipes:
            assert not any(name in dep.read_text() for name in required_headers), f'needs clang -MJ rebuild: {obj}'
        base_dependencies.append(pin(dep))
    return objects, recipes, dependencies, base_dependencies


def compile_supplies(repo, out, link_path, components, run, pin, pll_rail=False):
    spec_path = repo / 'native/ios26-video/SUPPLY-SOURCES.json'
    spec = json.loads(spec_path.read_text())
    for item in spec['inputs']:
        assert pin(Path(item['path']))['sha256'] == item['sha256'], item['path']
    pll_inputs=[]
    if pll_rail:
        path=repo/'native/ios26-video/PLL-RAIL-SOURCES.json'
        pll_spec=json.loads(path.read_text());pll_inputs=[pin(path)]
        for item in pll_spec['inputs']+pll_spec['public_sources']:
            assert pin(Path(item['path']))['sha256']==item['sha256'],item['path']
            pll_inputs.append(pin(Path(item['path'])))
    folder = out / 'supplies'
    folder.mkdir()
    objects, recipes, dependencies, base_dependencies = native_graph(repo, folder, link_path, components,
        run, pin, ['ZornGen7DarwinBoardOwner.h'])
    board_objects = [p for p in objects if Path(p).name == '1374-ZornGen7DarwinBoardOwner.cpo']
    assert len(board_objects) == 1
    board_recipe = recipes[board_objects[0]]
    assert pin(board_recipe)['sha256'] == spec['board_recipe_sha256']
    args = json.loads(board_recipe.read_text())['arguments']; vfs = overlays(args)
    board_virtual = Path(args[args.index('-xc++') + 1])
    board_source = effective(board_virtual, vfs)
    assert pin(board_source)['sha256'] == spec['board_source_sha256']
    headers = [p for p in dependency_paths(args) if p.name == 'ZornGen7DarwinBoardOwner.h']
    assert len(headers) == 1
    header_virtual = headers[0]; header_source = effective(header_virtual, vfs)
    assert pin(header_source)['sha256'] == spec['board_header_sha256']
    header = header_source.read_text()
    marker = '\nprotected:\n    void free() override;'
    assert header.count(marker) == 1
    new_header = header.replace(marker, '\n#include "IrisSupplyMethods26.inc"\n' + marker)
    source = board_source.read_text()
    marker = 'struct ZornGen7DarwinBoardOwner::Storage {\n'
    assert source.count(marker) == 1
    new_source = source.replace(marker, '#include "IrisSupplyStorage26.inc"\n\n' + marker +
                                '    IrisSupplyStorage26 iris_supplies;\n', 1)
    new_source += '\n#include "IrisSupplyOwner26.inc"\n'
    assert new_header.replace('\n#include "IrisSupplyMethods26.inc"\n', '') == header
    assert new_source.removesuffix('\n#include "IrisSupplyOwner26.inc"\n').replace(
        '#include "IrisSupplyStorage26.inc"\n\n', '').replace('    IrisSupplyStorage26 iris_supplies;\n', '') == source
    methods='\n#include "IrisSupplyMethods26.inc"\n'
    if pll_rail:
        methods+='\n#include "IrisPllRailMethods26.inc"\n'
        methods+='\n#include "IrisMmcxRailMethods26.inc"\n'
        methods+='\n#include "IrisResourcesMethods26.inc"\n'
        methods+='\n#include "IrisPllClocksMethods26.inc"\n'
        methods+='\n#include "IrisInterfaceMethods26.inc"\n'
        methods+='\n#include "IrisClockProbeMethods26.inc"\n'
        methods+='\n#include "IrisRcgClocksMethods26.inc"\n'
        methods+='\n#include "IrisDividerClocksMethods26.inc"\n'
        methods+='\n#include "IrisBranchClocksMethods26.inc"\n'
        methods += '\n#include "IrisStartupMethods26.inc"\n'
        new_header=new_header.replace('\n#include "IrisSupplyMethods26.inc"\n',methods)
        new_source=new_source.replace('#include "IrisSupplyStorage26.inc"',
            '#include "IrisSupplyStorage26.inc"\n#include "IrisPllRailStorage26.inc"\n#include "IrisResourcesStorage26.inc"\n#include "IrisPllClocksStorage26.inc"\n#include "IrisInterfaceStorage26.inc"\n#include "IrisClockProbeStorage26.inc"')
        new_source=new_source.replace('    IrisSupplyStorage26 iris_supplies;\n',
            '    IrisSupplyStorage26 iris_supplies;\n    IrisPllRailStorage26 iris_pll_rail;\n    IrisResourcesStorage26 iris_resources;\n    IrisPllClocksStorage26 iris_pll_clocks;\n    IrisInterfaceStorage26 iris_interface;\n    IrisClockProbeStorage26 iris_clock_probe;\n')
        new_source+='\n#include "IrisPllRailOwner26.inc"\n'
        new_source=new_source.replace('#include "IrisPllRailStorage26.inc"',
            '#include "IrisPllRailStorage26.inc"\n#include "IrisMmcxRailStorage26.inc"')
        new_source=new_source.replace('    IrisPllRailStorage26 iris_pll_rail;',
            '    IrisPllRailStorage26 iris_pll_rail;\n    IrisMmcxRailStorage26 iris_mmcx_rail;')
        new_source+='\n#include "IrisMmcxRailOwner26.inc"\n'
        new_source+='\n#include "IrisResourcesOwner26.inc"\n'
        new_source+='\n#include "IrisPllClocksOwner26.inc"\n'
        new_source+='\n#include "IrisInterfaceOwner26.inc"\n'
        new_source+='\n#include "IrisClockProbeOwner26.inc"\n'
        new_source=new_source.replace('#include "IrisClockProbeStorage26.inc"',
            '#include "IrisClockProbeStorage26.inc"\n#include "IrisRcgClocksStorage26.inc"')
        new_source=new_source.replace('    IrisClockProbeStorage26 iris_clock_probe;',
            '    IrisClockProbeStorage26 iris_clock_probe;\n    IrisRcgClocksStorage26 iris_rcg_clocks;')
        new_source+='\n#include "IrisRcgClocksOwner26.inc"\n'
        new_source=new_source.replace('#include "IrisRcgClocksStorage26.inc"',
            '#include "IrisRcgClocksStorage26.inc"\n#include "IrisDividerClocksStorage26.inc"')
        new_source=new_source.replace('    IrisRcgClocksStorage26 iris_rcg_clocks;',
            '    IrisRcgClocksStorage26 iris_rcg_clocks;\n    IrisDividerClocksStorage26 iris_divider_clocks;')
        new_source+='\n#include "IrisDividerClocksOwner26.inc"\n'
        new_source=new_source.replace('#include "IrisDividerClocksStorage26.inc"',
            '#include "IrisDividerClocksStorage26.inc"\n#include "IrisBranchClocksStorage26.inc"')
        new_source=new_source.replace('    IrisDividerClocksStorage26 iris_divider_clocks;',
            '    IrisDividerClocksStorage26 iris_divider_clocks;\n    IrisBranchClocksStorage26 iris_branch_clocks;')
        new_source+='\n#include "IrisBranchClocksOwner26.inc"\n'

        before='    s.owned_native_graph=s.clocks->materializeGmuGraph(s.owned_native_clock_graph->graph,*this);'
        assert new_source.count(before)==1
        new_source=new_source.replace(before,'#include "IrisInterfaceGraph26.inc"')

        # Both references are already retained in captureOwnedDdrMetadata.
        capture = '    s.native_cx_root=&root;'
        publish = '                    return client?87:88;'
        assert new_source.count(capture) == 1 and new_source.count(publish) == 1
        new_source = new_source.replace(capture, capture + '\n    s.iris_resources.treeOwner = &treeOwner;')
        new_source = new_source.replace(publish, '                    if (!client) board.scheduleIrisProbeLocked26();\n' + publish)
        new_source += '\n#include "IrisStartupSequence26.inc"\n#include "IrisStartupOwner26.inc"\n'
    h = folder / header_source.name; h.write_text(new_header)
    s = folder / board_source.name; s.write_text(new_source)
    changed_inputs = [pin(board_source), pin(header_source), pin(h), pin(s), pin(spec_path),*pll_inputs]
    affected = []
    for obj in objects:
        if obj not in recipes:
            continue
        recipe = recipes[obj]; data = json.loads(recipe.read_text()); command = data['arguments']
        paths = [Path(p) for p in dependencies[obj].read_text().replace('\\\n', ' ').split()[1:]]
        users = [p for p in paths if p.name == 'ZornGen7DarwinBoardOwner.h']
        if not users:
            continue
        assert '-MF' in command, f'needs C++ dependency-output recipe: {recipe}'
        mapping = overlays(command)
        # These are the current effective declarations, not stale .d virtual paths.
        for p in users:
            assert pin(effective(p, mapping))['sha256'] in spec['header_variants'], (recipe, p)
        affected.append((obj, recipe, data, users, mapping))
    replacements, receipts = {}, []
    for obj, recipe, data, users, mapping in affected:
        command = list(data['arguments']); target = folder / Path(obj).name
        roots = []
        for n, p in enumerate(users):
            previous = effective(p, mapping)
            original = previous.read_text()
            marker = '\nprotected:\n    void free() override;'
            assert original.count(marker) == 1
            modified = folder / (target.name + f'.{n}.header.h')
            modified.write_text(original.replace(marker, methods + marker))
            changed_inputs += [pin(previous), pin(modified)]
            for path in (p, previous):
                roots.append(dict(type='file', name=str(path), **{'external-contents': str(modified)}))
        if obj == board_objects[0]:
            roots.append(dict(type='file', name=str(board_virtual), **{'external-contents': str(s)}))
            roots.append(dict(type='file', name=str(board_source), **{'external-contents': str(s)}))
        overlay = target.with_suffix('.iris-vfs.json')
        overlay.write_text(json.dumps(dict(version=0, roots=roots, **{'use-external-names': False}), indent=2) + '\n')
        command[command.index('-o') + 1] = str(target)
        for i,arg in enumerate(command[:-1]):
            if arg=='-MF':command[i+1]=str(target.with_suffix('.d'))
        command += ['-ivfsoverlay', str(overlay), '-I', str(repo / 'native/ios26-video')]
        Path(str(target) + '.command.json').write_text(json.dumps(dict(arguments=command, cwd=data['cwd']), indent=2) + '\n')
        if pll_rail:
            # New board interfaces depend on the extended native CCF ABI.
            # Produce dependencies now; compile once with those exact headers
            # in compile_clocks. Never label this intermediate stage compiled.
            dep_command=list(command);i=dep_command.index('-o');del dep_command[i:i+2]
            if '-c' in dep_command:dep_command.remove('-c')
            dep_command+=['-M']
            result=run(dep_command,Path(data['cwd']),target.with_suffix('.dependency.log'))
            result.update(recipe=pin(recipe),overlay=pin(overlay),compiled=False,pending_object=str(target),
                compile_recipe=pin(Path(str(target)+'.command.json')))
        else:
            result=run(command,Path(data['cwd']),target.with_suffix('.log'))
            result.update(recipe=pin(recipe),object=pin(target),overlay=pin(overlay))
        receipts.append(result); replacements[obj] = str(target)
        # Retain every effective project header/source used for the rebuild.
        inputs = [effective(p, overlays(command)) for p in dependency_paths(command)]
        result['project_inputs'] = [pin(p) for p in dict.fromkeys(inputs)
                                    if p.is_file() and str(p).startswith(str(repo.parent) + '/')]
    assert board_objects[0] in replacements and len(replacements) == spec['affected_objects']
    (folder / 'unaffected-base-dependencies.json').write_text(json.dumps(base_dependencies, indent=2) + '\n')
    changed_inputs.append(pin(folder / 'unaffected-base-dependencies.json'))
    return replacements, receipts, changed_inputs
