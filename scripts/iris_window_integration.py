"""Stage and compile the optional Iris CPU window in exact K80 native sources."""
import hashlib
import json
from pathlib import Path

INPUTS = {
    '1088-IOMemoryDescriptor.cpo.command.json': 'c5fdb751971b50c2da9a4c057e24a1df5c4256fce4ef79dd1dffda01a99aefc7',
    '0327-io_map.o.command.json': 'caf0a3b955c553b0c1b5ea7b01f7a075a3762d32c97b67d1e8a6dcff86210ee7',
    '0341-machine_routines.o.command.json': '2e6f2cdfc7b70b065560db6ed3e4a530ec111cabad23aae1883cb434ba5e6992',
}


def transform(name, source):
    if name == 'IOMemoryDescriptor.cpp':
        edits = [
            ('\n#if 0\n#define DEBG(fmt, args...)',
             '\n#include "ZornIrisWindowLease26.inc"\n\n#if 0\n#define DEBG(fmt, args...)'),
            ('if(!zornZapMapRangeAllowed(this,physAddr,segLen)){',
             'if(!zornZapMapRangeAllowed(this,physAddr,segLen) || !zornIrisMapRangeAllowed(this,physAddr,segLen)){'),
            ('!zornZapPhysicalMappingAllowed(this,offset,length)){',
             '(!zornZapPhysicalMappingAllowed(this,offset,length) || !zornIrisPhysicalMappingAllowed(this,offset,length))){'),
        ]
    else:
        length = 'size' if name == 'io_map.c' else 'len'
        call = f'if (!zorn26_zap_raw_map_allowed(phys_addr,{length})) return 0;'
        edits = [
            ('extern bool zorn26_zap_raw_map_allowed(uint64_t,uint64_t);',
             'extern bool zorn26_zap_raw_map_allowed(uint64_t,uint64_t);\nextern bool zorn26_iris_raw_map_allowed(uint64_t,uint64_t);'),
            (call, call + f'\n\tif (!zorn26_iris_raw_map_allowed(phys_addr,{length})) return 0;'),
        ]
    result = source
    for old, new in edits:
        if result.count(old) != 1 or new in result:
            raise ValueError(f'{name}: expected one original integration site')
        result = result.replace(old, new, 1)
    # Preserve every other byte, including the original GPU ZAP lease.
    restored = result
    for old, new in reversed(edits):
        restored = restored.replace(new, old, 1)
    assert restored == source
    return result


def compile_window(repo, out, components, run, pin):
    folder = out / 'window'
    source_dir = folder / 'source'
    source_dir.mkdir(parents=True)
    for source in (repo / 'native/ios26-video/ZornIrisWindowLease26.inc',
                   repo / 'native/video/board/ZornIrisResources.h'):
        (source_dir / source.name).write_bytes(source.read_bytes())
    replacements, receipts = {}, []
    for name, sha in INPUTS.items():
        recipe_path = components / name
        recipe = json.loads(recipe_path.read_text())
        command = list(recipe['arguments'])
        language = '-xc++' if '-xc++' in command else '-xc'
        source = Path(command[command.index(language) + 1])
        assert pin(source)['sha256'] == sha, f'changed native input: {source}'
        target_source = source_dir / source.name
        original = source.read_text()
        modified = transform(source.name, original)
        try:
            transform(source.name, modified)
        except ValueError:
            pass
        else:
            raise AssertionError('repeated transform must be refused')
        target_source.write_text(modified)
        old_object = command[command.index('-o') + 1]
        target = folder / Path(old_object).name
        command[command.index(language) + 1] = str(target_source)
        command[command.index('-o') + 1] = str(target)
        for i, value in enumerate(command[:-1]):
            if value == '-MF': command[i + 1] = str(target.with_suffix('.d'))
        command[1:1] = ['-I', str(source.parent)]
        receipt = run(command, Path(recipe['cwd']), target.with_suffix('.log'))
        receipt.update(recipe=pin(recipe_path), original_source=pin(source),
                       source=pin(target_source), object=pin(target))
        receipts.append(receipt)
        replacements[old_object] = str(target)
    return replacements, receipts
