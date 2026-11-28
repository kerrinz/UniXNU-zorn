"""Bind native VDD rails to the existing supplied ARC algorithms."""
import json
from pathlib import Path
from iris_clock_sources import replace_once as one


def stage_mmcx(repo,original,modified,pin):
    spec=json.loads((repo/'native/ios26-video/MMCX-RAIL-SOURCES.json').read_text())
    for item in spec['native_files']:
        p=Path(item['path']);assert pin(p)['sha256']==item['sha256'],p
        assert not (original/p.name).exists(),p
        (original/p.name).write_bytes(p.read_bytes());text=p.read_text()
        if p.name=='ZornGen7ClockVddPrepare.h':
            text=one(text,'class NativeVddClassVote;class ClockVddRateChange;',
                'class NativeOwnedVddSupply;class NativeVddClassVote;class ClockVddRateChange;')
            text=one(text,'    void *unpublished_allocation_=nullptr;',
                '    NativeOwnedVddSupply *supplied_=nullptr;\n'
                '    bool suppliedVoltage(int32_t, int32_t, CoreVoltageResult &);\n'
                '    bool suppliedEnable(CoreEnableResult &);\n'
                '    bool suppliedDisable(CoreDisableResult &);\n'
                '    void *unpublished_allocation_=nullptr;')
        elif p.name=='ZornGen7ClockVddPrepare.cpp':
            for method in ('voltage','enable','disable'):
                start=text.index('bool NativeVddRail::'+method+'Actual(')
                at=text.index('void *original=nullptr;',start)
                call={'voltage':'suppliedVoltage(low,high,out)','enable':'suppliedEnable(out)','disable':'suppliedDisable(out)'}[method]
                text=text[:at]+f'if(supplied_)return {call};'+text[at:]
        else:
            text=one(text,'    friend class ::ZornGen7DarwinBoardOwner;',
                '    friend class ::ZornGen7DarwinBoardOwner;\n    friend class NativeOwnedVddSupply;')
        (modified/p.name).write_text(text)
    return spec['header_variants']
