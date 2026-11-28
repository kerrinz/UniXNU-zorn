"""Source-preserving extension of the existing native PLL backend for VIDEOCC."""
import json
from pathlib import Path


def replace_once(text, old, new):
    assert text.count(old) == 1, old
    return text.replace(old, new, 1)


def project(name, text):
    if name == 'ZornGen7GmuPll1Enable.h':
        text = replace_once(text, 'MiCodeD9e81e6GccFixedGpll6Ao };',
            'MiCodeD9e81e6GccFixedGpll6Ao, MiCodeD9e81e6VideoPll0, MiCodeD9e81e6VideoPll1 };')
        text = replace_once(text, 'return gccAoFixedPll(s) ||',
            'return s==PllEnableSource::MiCodeD9e81e6VideoPll0 || s==PllEnableSource::MiCodeD9e81e6VideoPll1 || gccAoFixedPll(s) ||')
        text = replace_once(text, 'case PllEnableSource::MiCodeD9e81e6PineapplePll0:return 0u;',
            'case PllEnableSource::MiCodeD9e81e6VideoPll0:\n    case PllEnableSource::MiCodeD9e81e6PineapplePll0:return 0u;')
        text = replace_once(text, 'case PllEnableSource::MiCodeD9e81e6PineapplePll1:return 0x1000u;',
            'case PllEnableSource::MiCodeD9e81e6VideoPll1:\n    case PllEnableSource::MiCodeD9e81e6PineapplePll1:return 0x1000u;')
    elif name == 'ZornGen7GmuPll1Rate.h':
        text = replace_once(text, 'MiCodeD9e81e6PineapplePll0LucidOle };', '''MiCodeD9e81e6PineapplePll0LucidOle, MiCodeD9e81e6VideoPll0LucidOle, MiCodeD9e81e6VideoPll1LucidOle };
constexpr bool pllRateSourceKnown(Pll1Source s) {
    return s==Pll1Source::MiCodeD9e81e6PineappleLucidOle || s==Pll1Source::MiCodeD9e81e6PineapplePll0LucidOle ||
        s==Pll1Source::MiCodeD9e81e6VideoPll0LucidOle || s==Pll1Source::MiCodeD9e81e6VideoPll1LucidOle;
}
constexpr uint32_t pllRateSourceBase(Pll1Source s) {
    return (s==Pll1Source::MiCodeD9e81e6PineapplePll0LucidOle || s==Pll1Source::MiCodeD9e81e6VideoPll0LucidOle)?0u:0x1000u;
}''')
    elif name == 'ZornGen7GmuPll1Rate.cpp':
        old='source_==Pll1Source::MiCodeD9e81e6PineapplePll0LucidOle?0u:0x1000u'
        assert text.count(old)==3; text=text.replace(old,'pllRateSourceBase(source_)')
        old='(source_!=Pll1Source::MiCodeD9e81e6PineappleLucidOle && source_!=Pll1Source::MiCodeD9e81e6PineapplePll0LucidOle)'
        assert text.count(old)==2; text=text.replace(old,'!pllRateSourceKnown(source_)')
    elif name == 'ZornGen7GmuPll1Prepare.cpp':
        text=replace_once(text,'#include "ZornGen7GmuPll1Prepare.h"',
            '#include "ZornGen7GmuPll1Prepare.h"\n#include "LucidOleConfigure.h"')
        text=replace_once(text,'source==PllEnableSource::MiCodeD9e81e6PineapplePll0?0u:0x1000u','pllSourceBase(source)')
        old='source_!=PllEnableSource::MiCodeD9e81e6PineapplePll1 && source_!=PllEnableSource::MiCodeD9e81e6PineapplePll0'
        text=replace_once(text,old,old+' && source_!=PllEnableSource::MiCodeD9e81e6VideoPll0 && source_!=PllEnableSource::MiCodeD9e81e6VideoPll1')
        begin=text.index('bool GmuPll1Prepare::configureActual(')
        end=text.index('bool GmuPll1Prepare::standbyActual(',begin)
        text=text[:begin]+'''bool GmuPll1Prepare::configureActual(const NativePll1Configuration &config)
{
    struct Bus {
        GmuPll1Prepare &owner;
        bool fits(uint32_t at) const {return owner.fits(at);}
        uint32_t read(uint32_t at) {return owner.read(at);}
        void write(uint32_t at,uint32_t value) {owner.write(at,value);}
        void update(uint32_t at,uint32_t mask,uint32_t value) {owner.update(at,mask,value);}
        void barrier() {OSSynchronizeIO();}
    } bus{*this};
    const auto raw=ZornLucidOle::configure(bus,pllSourceBase(source_),config);
    if(!raw.source_return_available)return false;
    if(raw.source_return){returned(raw.source_return);return false;}
    return true;
}
'''+text[end:]
    return text


def stage_sources(repo, folder, pin):
    manifest=repo/'native/ios26-video/CLOCK-SOURCES.json'
    spec=json.loads(manifest.read_text()); original=folder/'original'; modified=folder/'modified'
    original.mkdir(parents=True); modified.mkdir()
    for item in spec['native_files']:
        path=Path(item['path']); assert pin(path)['sha256']==item['sha256'],path
        (original/path.name).write_bytes(path.read_bytes())
        (modified/path.name).write_text(project(path.name,path.read_text()))
    for item in spec['public_sources']:
        assert pin(Path(item['path']))['sha256']==item['sha256'],item['path']
    return spec,original,modified
