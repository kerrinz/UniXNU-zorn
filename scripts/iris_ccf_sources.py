"""Extend the actual native CCF dispatch without changing existing identities."""
import json
from pathlib import Path
from iris_clock_sources import replace_once


def project(name, text):
    rate_pair = '(ops_==NativeRateOps::MiCodePineapplePll1LucidOle || ops_==NativeRateOps::MiCodePineapplePll0LucidOle)'
    prep_source = 'node.ops_==NativePrepareOps::MiCodePineapplePll0LucidOle?PllEnableSource::MiCodeD9e81e6PineapplePll0:PllEnableSource::MiCodeD9e81e6PineapplePll1'
    if name == 'ZornGen7NativeClockRound.h':
        text=replace_once(text,'MiCodeGccFixedGpll6Ao};','''MiCodeGccFixedGpll6Ao,MiCodeVideoPll0LucidOle,MiCodeVideoPll1LucidOle};
constexpr bool nativeVideoPll(NativeRateOps s) {
    return s==NativeRateOps::MiCodeVideoPll0LucidOle || s==NativeRateOps::MiCodeVideoPll1LucidOle;
}
constexpr bool nativeLucidPll(NativeRateOps s) {
    return nativeVideoPll(s) || s==NativeRateOps::MiCodePineapplePll0LucidOle || s==NativeRateOps::MiCodePineapplePll1LucidOle;
}''')
        text=replace_once(text,'case NativeRateOps::MiCodePineapplePll1LucidOle:return 0x1000u;',
            'case NativeRateOps::MiCodeVideoPll1LucidOle:\n    case NativeRateOps::MiCodePineapplePll1LucidOle:return 0x1000u;')
        text=replace_once(text,'case NativeRateOps::MiCodePineapplePll0LucidOle:',
            'case NativeRateOps::MiCodeVideoPll0LucidOle:\n    case NativeRateOps::MiCodePineapplePll0LucidOle:')
    elif name == 'ZornGen7NativeCcfPrepare.h':
        text=replace_once(text,'MiCodeGccFixedLucidOleAoVdd\n};','''MiCodeGccFixedLucidOleAoVdd,MiCodeVideoPll0LucidOle,MiCodeVideoPll1LucidOle
};
constexpr PllEnableSource nativePllPrepareSource(NativePrepareOps s) {
    switch(s) {
    case NativePrepareOps::MiCodePineapplePll0LucidOle:return PllEnableSource::MiCodeD9e81e6PineapplePll0;
    case NativePrepareOps::MiCodePineapplePll1LucidOle:return PllEnableSource::MiCodeD9e81e6PineapplePll1;
    case NativePrepareOps::MiCodeVideoPll0LucidOle:return PllEnableSource::MiCodeD9e81e6VideoPll0;
    case NativePrepareOps::MiCodeVideoPll1LucidOle:return PllEnableSource::MiCodeD9e81e6VideoPll1;
    default:return PllEnableSource::Unknown;
    }
}
constexpr bool nativeLucidPrepare(NativePrepareOps s) {
    return nativePllPrepareSource(s)!=PllEnableSource::Unknown;
}''')
    elif name == 'ZornGen7ClockVddRateChange.cpp':
        old='ops_!=ZornGen7Clock::NativeRateOps::MiCodePineapplePll0LucidOle && ops_!=ZornGen7Clock::NativeRateOps::MiCodePineapplePll1LucidOle'
        text=replace_once(text,old,'!ZornGen7Clock::nativeLucidPll(ops_)')
    elif name in ('ZornGen7NativeClockRound.cpp','ZornGen7NativeClockRecalc.cpp'):
        expected=2 if name.endswith('Round.cpp') else 1
        assert text.count(rate_pair)==expected
        text=text.replace(rate_pair,'nativeLucidPll(ops_)')
    elif name == 'ZornGen7NativeClockCoreStateInit.cpp':
        old='case NativeRateOps::MiCodePineapplePll0LucidOle:'
        assert text.count(old)==2
        text=text.replace(old,'case NativeRateOps::MiCodeVideoPll0LucidOle:case NativeRateOps::MiCodeVideoPll1LucidOle:'+old)
    elif name == 'ZornGen7NativeCcfParentMigration.cpp':
        text=replace_once(text,'switch (node->round_.ops_) {','''switch (node->round_.ops_) {
    case NativeRateOps::MiCodeVideoPll0LucidOle:
    case NativeRateOps::MiCodeVideoPll1LucidOle: {
        const auto expected=node->round_.ops_==NativeRateOps::MiCodeVideoPll0LucidOle?
            NativePrepareOps::MiCodeVideoPll0LucidOle:NativePrepareOps::MiCodeVideoPll1LucidOle;
        const auto *p=life->atomic_.pll;
        return life->ops_==expected && p && cell(p->flags,1) &&
            p->source==nativePllPrepareSource(expected) && same(p->controller);
    }''')
    elif name == 'ZornGen7NativeClockRoot.cpp':
        text=replace_once(text,'switch (ops.rate) {','''switch (ops.rate) {
    case NativeRateOps::MiCodeVideoPll0LucidOle:return ops.prepare==NativePrepareOps::MiCodeVideoPll0LucidOle;
    case NativeRateOps::MiCodeVideoPll1LucidOle:return ops.prepare==NativePrepareOps::MiCodeVideoPll1LucidOle;''')
        before='    if(init->ops->rate==NativeRateOps::MiCodePineapplePll0LucidOle) {'
        text=replace_once(text,before,'''    if(nativeVideoPll(init->ops->rate)) {
        const auto &provider=*init->provider;const auto *binding=provider.atomic.pll;
        if(init->num_parents!=1 || init->flags || !provider.pll_prepare || !provider.pll_rate || !provider.vdd || !provider.rate_hooks ||
           !binding || binding->source!=nativePllPrepareSource(init->ops->prepare) ||
           provider.pll_prepare->atomic!=binding || binding->controller.mapped!=provider.controller.mapped ||
           binding->controller.bytes!=provider.controller.bytes || binding->controller.source_word_origin!=provider.controller.source_word_origin) {fail();return;}
        const char *expected=init->ops->rate==NativeRateOps::MiCodeVideoPll0LucidOle?"video_cc_pll0":"video_cc_pll1";
        constexpr size_t extent=sizeof("video_cc_pll0");
        if(name.extent!=extent){fail();return;}for(size_t i=0;i<extent;++i)if(name.bytes[i]!=expected[i]){fail();return;}
    }
'''+before)
    elif name in ('ZornGen7NativeCcfPrepare.cpp','ZornGen7NativeCcfEnable.cpp','ZornGen7NativeCcfDisable.cpp'):
        text=replace_once(text,'case NativePrepareOps::MiCodePineapplePll0LucidOle:',
            'case NativePrepareOps::MiCodeVideoPll0LucidOle:\n    case NativePrepareOps::MiCodeVideoPll1LucidOle:\n    case NativePrepareOps::MiCodePineapplePll0LucidOle:')
        if name.endswith('Disable.cpp'):
            text=replace_once(text,'const bool pll0=node.ops_==NativePrepareOps::MiCodePineapplePll0LucidOle;const bool gpu=pll0 || node.ops_==NativePrepareOps::MiCodePineapplePll1LucidOle;',
                'const bool programmable=nativeLucidPrepare(node.ops_);')
            text=replace_once(text,'pll0?PllEnableSource::MiCodeD9e81e6PineapplePll0:gpu?PllEnableSource::MiCodeD9e81e6PineapplePll1:PllEnableSource::MiCodeD9e81e6GccFixedGpll0',
                'programmable?nativePllPrepareSource(node.ops_):PllEnableSource::MiCodeD9e81e6GccFixedGpll0')
            text=replace_once(text,'if (gpu &&','if (programmable &&')
        else:text=replace_once(text,prep_source,'nativePllPrepareSource(node.ops_)')
    elif name == 'ZornGen7NativeCcfUnprepare.cpp':
        old='(node.ops_==NativePrepareOps::MiCodePineapplePll1LucidOle || node.ops_==NativePrepareOps::MiCodePineapplePll0LucidOle)'
        assert text.count(old)==2;text=text.replace(old,'nativeLucidPrepare(node.ops_)')
        text=replace_once(text,prep_source,'nativePllPrepareSource(node.ops_)')
    elif name == 'ZornGen7NativeCcfSetRate.cpp':
        old=rate_pair.replace('ops_','node->round_.ops_');assert text.count(old)==2
        text=text.replace(old,'nativeLucidPll(node->round_.ops_)')
        text=replace_once(text,rate_pair.replace('ops_','node.round_.ops_'),'(nativeLucidPll(node.round_.ops_))')
        old='node.round_.ops_==NativeRateOps::MiCodePineapplePll0LucidOle?Pll1Source::MiCodeD9e81e6PineapplePll0LucidOle:Pll1Source::MiCodeD9e81e6PineappleLucidOle'
        text=replace_once(text,old,'nativePllRateSource(node.round_.ops_)')
        text=replace_once(text,'namespace ZornGen7Clock {','''namespace ZornGen7Clock {
namespace {
constexpr Pll1Source nativePllRateSource(NativeRateOps s) {
    switch(s) {
    case NativeRateOps::MiCodePineapplePll0LucidOle:return Pll1Source::MiCodeD9e81e6PineapplePll0LucidOle;
    case NativeRateOps::MiCodePineapplePll1LucidOle:return Pll1Source::MiCodeD9e81e6PineappleLucidOle;
    case NativeRateOps::MiCodeVideoPll0LucidOle:return Pll1Source::MiCodeD9e81e6VideoPll0LucidOle;
    case NativeRateOps::MiCodeVideoPll1LucidOle:return Pll1Source::MiCodeD9e81e6VideoPll1LucidOle;
    default:return Pll1Source::Unknown;
    }
}
}''')
    else:raise ValueError(name)
    return text


def stage_ccf(repo, original, modified, pin):
    spec=json.loads((repo/'native/ios26-video/CCF-SOURCES.json').read_text())
    for item in spec['native_files']:
        path=Path(item['path']);assert pin(path)['sha256']==item['sha256'],path
        assert not (original/path.name).exists(),path
        (original/path.name).write_bytes(path.read_bytes())
        (modified/path.name).write_text(project(path.name,path.read_text()))
    return spec
