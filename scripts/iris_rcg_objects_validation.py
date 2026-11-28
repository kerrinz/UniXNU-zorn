"""Validate real VIDEOCC RCG objects and board methods at explicit host boundaries."""
import json
import re
from pathlib import Path
from iris_pll_objects_validation import declaration
from iris_supply_integration import overlays, effective, dependency_paths


def check_rcg_objects(repo, folder, recipe, run, pin):
    out=folder/'rcg-objects-host';out.mkdir()
    command=json.loads(recipe.read_text())['arguments'];mapping=overlays(command)
    headers={}
    for path in dependency_paths(command):
        if path.suffix=='.h' and effective(path,mapping).is_file():headers.setdefault(path.name,effective(path,mapping))
    used=[]
    def get(kind,name):
        for path in headers.values():
            if re.search(r'\b'+kind+r'\s+'+name+r'\b[^;{]*\{',path.read_text()):
                used.append(pin(path));return declaration(path.read_text(),kind,name)
        raise AssertionError(name)
    base=folder/'objects-host/ZornGen7NativeClockRoot.h'
    fixture=out/base.name
    fixture.write_text(base.read_text()+'\nnamespace ZornGen7Clock {\n'+'\n'.join([
        get('enum class','ClockCoreFactoryAssessment'),get('enum class','ClockRegistrationAssessment'),
        get('struct','ClockCoreFactoryResult'),get('enum class','NativeClockProviderKind'),
        get('enum class','ClockNamespaceAssessment')])+'\n}\n')
    board=effective(Path(command[command.index('-xc++')+1]),mapping)
    owner=repo/'native/ios26-video/IrisPllClocksOwner26.inc'
    helper=owner.read_text().split('IOReturn ZornGen7DarwinBoardOwner::prepareIrisPllClocks26()')[0]
    owner_fixture=out/'IrisRcgOwnerActual.inc'
    owner_fixture.write_text(declaration(board.read_text(),'struct','OwnedBoardXo')+'\n'+helper)
    sources=json.loads((repo/'native/ios26-video/RCG-SOURCES.json').read_text())
    for item in sources['public_files']:
        assert pin(Path(item['path']))['sha256']==item['sha256']
    source=repo.parent/'zorn-kernel/drivers/clk/qcom/videocc-pineapple.c'
    public=source.read_text();model=(repo/'native/ios26-video/IrisRcgClock26.cpp').read_text()
    enum=declaration((repo.parent/'zorn-kernel/drivers/clk/qcom/vdd-level.h').read_text(),'enum','vdd_levels')
    symbols=re.findall(r'\bVDD_[A-Z0-9_]+\b',re.sub(r'/\*.*?\*/','',enum,flags=re.S))
    fixup=public[public.index('static void video_cc_pineapple_fixup_pineapplev2'):public.index('static void video_cc_pineapple_fixup_cliffs')]
    tables={}
    for kind in ('ahb','mvs0','mvs1','sleep','xo'):
        name='video_cc_'+kind+'_clk_src';block=declaration(public,'struct clk_rcg2',name)
        assert f'.name = "{name}"' in block and '.flags = CLK_SET_RATE_PARENT' in block
        entries=re.findall(r'\[(VDD_[A-Z0-9_]+)\]\s*=\s*(\d+)',block)
        if not entries:
            assert kind in ('ahb','xo') and '.vdd_data' not in block
            tables[kind]=None;continue
        expected=[0]*symbols.index('VDD_NUM')
        for key,value in entries:expected[symbols.index(key)]=int(value)
        for key,value in re.findall(re.escape(name)+r'\.clkr\.vdd_data\.rate_max\[(VDD_[A-Z0-9_]+)\]\s*=\s*(\d+)',fixup):
            expected[symbols.index(key)]=int(value)
        if kind=='sleep' and len(expected)>2 and expected[2]==32000:
            expected[2]=32768
        native=list(map(int,re.search(r'video'+kind.capitalize()+r'Max26\[\]=\{([^}]+)',model).group(1).split(',')))
        assert native==expected,(kind,native,expected)
        tables[kind]=expected
        assert ('.vdd_class = &vdd_mm' in block) if kind=='sleep' else ('.vdd_classes = video_cc_pineapple_regulators' in block)
    regulators=re.search(r'video_cc_pineapple_regulators\[\]\s*=\s*\{([^}]+)',public).group(1)
    assert re.findall(r'&([a-z0-9_]+)',regulators)==['vdd_mm','vdd_mxc']
    # Read fixed-clock values from the pinned native ADT and independently
    # match them with its actual Recovery FDT anchor. No assumed 32 kHz getter.
    from iris_native_adt import load_sources,native_index
    spec,dt,codec=load_sources();tree=Path(spec['base_adt']['path']).read_bytes()
    paths,_=native_index(codec.parse_adt(tree));props=dict(paths['/soc/clocks/sleep_clk'][0])
    assert props[b'compatible']==b'fixed-clock\0' and props[b'clock-output-names']==b'sleep_clk\0'
    source_tree=dt.read_fdt(Path(spec['recovery_fdt']['path']).read_bytes())
    for part in ('soc','clocks','sleep_clk'):
        source_tree=next(node for node in source_tree.children if node.name==part)
    assert int.from_bytes(props[b'clock-frequency'],'little')==source_tree.scalar('clock-frequency')
    sleep_header=out/'IrisSleepDtFixture.inc'
    sleep_header.write_text('static void loadSleepDtFixture(IORegistryEntry &node) {\n'+''.join(
        'node.properties['+json.dumps(k.decode())+'].bytes={'+','.join(map(str,v))+'};\n' for k,v in props.items())+'}\n')
    commands=[];tests=[]
    for name in ('rcg-objects','rcg-owner'):
        test=repo/'native/ios26-video/Test'/f'{name}.cpp';tests.append(pin(test));binary=out/name
        commands.append(run(['clang++','-std=c++17','-Wall','-Wextra','-Werror','-fsanitize=address,undefined',
            '-fno-omit-frame-pointer','-I',str(out),str(test),'-o',str(binary)],repo,out/(name+'-build.log')))
        commands.append(run([str(binary)],repo,out/(name+'-run.log')))
    result=dict(passed=True,commands=commands,tests=tests,fixture=pin(fixture),owner_fixture=pin(owner_fixture),
        declarations=list({p['path']:p for p in used}.values()),board=pin(board),source=pin(source),
        fmax=tables,sleep_fixture=pin(sleep_header),sleep_adt=spec['base_adt'],sleep_fdt=spec['recovery_fdt'],
        scope='Actual object/board methods with synthetic IOKit, allocator and CCF registration boundaries; no real CCF factory execution or hardware acceptance',
        hardware_qualified=False)
    (out/'result.json').write_text(json.dumps(result,indent=2)+'\n')
    return result
