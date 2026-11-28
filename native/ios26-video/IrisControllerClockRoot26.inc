/* SPDX-License-Identifier: GPL-2.0-only */
// Board-owned VIDC consumers of the registered K80 GCC and VIDEOCC providers.
struct NativeClockRoot::IrisControllerClocks {
    struct Gate {
        Core *core=nullptr;
        Consumer *user=nullptr;
        int32_t count=1;
        NativeCcfPrepareNode *lifecycle=nullptr;
        NativeCcfBulkSlot slot;
        ActualCcfBulkFields fields;
        NativeCcfBulk cycle;
        CcfBulkResult acquired{};
        CcfBulkReleaseResult released{};
        Gate(IORecursiveLock *prepare, IOSimpleLock *enable):
            slot(prepare,enable,&lifecycle), fields{&count,&slot,1}, cycle(fields) {}
        IOReturn take(IORecursiveLock *prepare, bool &cleanFailure, int32_t &sourceError) {
            acquired=cycle.prepareEnableActual();
            sourceError=acquired.source_return_available ? acquired.source_return : INT32_MIN;
            if (acquired.assessment!=CcfBulkAssessment::SourceReturned || !acquired.source_return_available ||
                acquired.source_return || acquired.prepare_entries_returned!=1 || acquired.enable_entries_returned!=1)
                return kIOReturnNotReady;
            IORecursiveLockLock(prepare);
            bool enabled=false;
            const bool observed=core->state.enabled(core->node,enabled);
            IORecursiveLockUnlock(prepare);
            if (!observed) {sourceError=INT32_MIN;return kIOReturnNotReady;}
            if (enabled) return kIOReturnSuccess;
            cleanFailure=drop();
            sourceError=cleanFailure ? -22 : INT32_MIN;
            return kIOReturnNotReady;
        }
        bool drop() {
            released=cycle.disableUnprepareActual();
            if (released.assessment!=CcfBulkReleaseAssessment::SourceVoidReturned ||
                released.disable_entries_returned!=1 || released.unprepare_entries_returned!=1) return false;
            // Start a new one-shot CCF operation only after this one is fully retired.
            cycle.~NativeCcfBulk();
            ::new(static_cast<void *>(&cycle)) NativeCcfBulk(fields);
            return true;
        }
    };
    Gate axi, mvs, hardware;
    Core *rateCore=nullptr;
    Consumer *rateUser=nullptr;
    alignas(NativeCcfSetRate) unsigned char setterStorage[sizeof(NativeCcfSetRate)];
    RateApplicationResult rateResult{};
    const NativeClockFirmwareNode &gcc, &video;
    IORecursiveLock *startup;
    OSObject &owner;
    unsigned held=0;
    bool ready=false, uncertain=false, hardwareHeld=false;
    IrisControllerClocks(const NativeClockFirmwareNode &g,const NativeClockFirmwareNode &v,
                         IORecursiveLock *s,OSObject &o,IORecursiveLock *prepare,IOSimpleLock *enable):
        axi(prepare,enable),mvs(prepare,enable),hardware(prepare,enable),gcc(g),video(v),startup(s),owner(o) {}
};

bool NativeClockRoot::bindIrisControllerClocks26(const NativeClockFirmwareNode &gcc,
    const NativeClockFirmwareNode &video, IORecursiveLock *startup, OSObject &owner)
{
    auto *prepare=registry_.framework_.prepare_gate;
    auto *enable=registry_.framework_.enable_gate;
    if (!NativeClockFirmwareNamespace::normal() || !startup || !IORecursiveLockHaveLock(startup) ||
        !prepare || !enable || !gcc.lifetime || !video.lifetime || !gcc.parent ||
        video.parent!=gcc.parent || !gcc.parent->lifetime || gcc.clock_cells!=1 || video.clock_cells!=1 ||
        !NativeClockFirmwareNamespace::equal(gcc.full_name,gcc.full_name_extent,"/gcc@100000",sizeof("/gcc@100000")) ||
        !NativeClockFirmwareNamespace::equal(video.full_name,video.full_name_extent,"/videocc",sizeof("/videocc")))
        return false;
    IORecursiveLockLock(prepare);
    auto finish=[&](bool ok){IORecursiveLockUnlock(prepare);return ok;};
    if (stopped_ || registry_.stopped_ || registry_.pending_) return finish(false);
    if (auto *c=irisControllerClocks_)
        return finish(c->ready && !c->uncertain && !c->held && c->startup==startup &&
                      &c->gcc==&gcc && &c->video==&video && &c->owner==&owner);
    void *mem=allocate(sizeof(IrisControllerClocks),alignof(IrisControllerClocks));
    if (!mem) return finish(false);
    auto *c=::new(mem) IrisControllerClocks(gcc,video,startup,owner,prepare,enable);
    irisControllerClocks_=c;
    owner.retain(); gcc.lifetime->retain(); video.lifetime->retain();
    auto bind=[&](Core *&target,Consumer *&user,const NativeClockFirmwareNode &provider,
                  uint32_t index,const char *name,size_t size,NativeRateOps rate) {
        NativeClockFirmwareSpecifier spec{&provider,&index,1};
        const auto got=firmware_.provider(spec);
        if (!got.returned || got.source_status || !got.hardware ||
            !actualCoreReady(*got.hardware,name,size,rate)) return false;
        for (auto *core=cores_;core;core=core->next)
            if (&core->hardware==got.hardware) {target=core;break;}
        if (!target || target->rpm_enabled ||
            !createConsumer(got.hardware,*gcc.parent,user) || !user ||
            user->lifecycle!=&target->lifecycle) return false;
        return true;
    };
    // Exact Recovery FDT specifiers. All three branch entries have scaling=0.
    c->ready=bind(c->axi.core,c->axi.user,gcc,188,"gcc_video_axi0_clk",sizeof("gcc_video_axi0_clk"),NativeRateOps::MiCodeGccVideoAxi0Branch2) &&
             bind(c->mvs.core,c->mvs.user,video,6,"video_cc_mvs0c_clk",sizeof("video_cc_mvs0c_clk"),NativeRateOps::MiCodeVideoBranch2) &&
             bind(c->hardware.core,c->hardware.user,video,2,"video_cc_mvs0_clk",sizeof("video_cc_mvs0_clk"),NativeRateOps::MiCodeVideoBranch2) &&
             bind(c->rateCore,c->rateUser,video,3,"video_cc_mvs0_clk_src",sizeof("video_cc_mvs0_clk_src"),NativeRateOps::MiCodeVideoMvs0Rcg2);
    if (c->ready) {
        c->axi.lifecycle=c->axi.user->lifecycle;
        c->mvs.lifecycle=c->mvs.user->lifecycle;
        c->hardware.lifecycle=c->hardware.user->lifecycle;
    }
    return finish(c->ready);
}

bool NativeClockRoot::releaseIrisControllerClocks26(IORecursiveLock *startup)
{
    auto *c=irisControllerClocks_;
    if (!NativeClockFirmwareNamespace::normal() || !startup || IORecursiveLockHaveLock(startup) ||
        !c || c->startup!=startup || !c->ready || c->uncertain || c->hardwareHeld || !c->held) return false;
    while (c->held) {
        auto &gate=c->held==2 ? c->mvs : c->axi;
        if (!gate.drop()) {c->uncertain=true;return false;}
        --c->held;
    }
    return true;
}

IOReturn NativeClockRoot::enableIrisControllerClocks26(IORecursiveLock *startup, bool &cleanFailure,
                                                      int32_t &sourceError)
{
    cleanFailure=false;sourceError=INT32_MIN;
    auto *c=irisControllerClocks_;
    if (!NativeClockFirmwareNamespace::normal() || !startup || IORecursiveLockHaveLock(startup) ||
        !c || c->startup!=startup || !c->ready || c->uncertain || c->held) return kIOReturnNotReady;
    while (c->held<2) {
        auto &gate=c->held==0 ? c->axi : c->mvs;
        const auto status=gate.take(registry_.framework_.prepare_gate,cleanFailure,sourceError);
        if (status!=kIOReturnSuccess) {
            if (cleanFailure && c->held)
                cleanFailure=releaseIrisControllerClocks26(startup);
            if (!cleanFailure) c->uncertain=true;
            return status;
        }
        ++c->held;
    }
    return kIOReturnSuccess;
}

IOReturn NativeClockRoot::enableIrisHardwareClock26(IORecursiveLock *startup, bool &cleanFailure,
                                                    int32_t &sourceError)
{
    sourceError=INT32_MIN;
    cleanFailure=false;
    auto *c=irisControllerClocks_;
    if (!NativeClockFirmwareNamespace::normal() || !startup || IORecursiveLockHaveLock(startup) ||
        !c || c->startup!=startup || !c->ready || c->uncertain || c->held!=2 || c->hardwareHeld)
        return kIOReturnNotReady;
    const auto status=c->hardware.take(registry_.framework_.prepare_gate,cleanFailure,sourceError);
    c->hardwareHeld=status==kIOReturnSuccess;
    if (status && !cleanFailure) c->uncertain=true;
    return status;
}

bool NativeClockRoot::releaseIrisHardwareClock26(IORecursiveLock *startup)
{
    auto *c=irisControllerClocks_;
    if (!NativeClockFirmwareNamespace::normal() || !startup || IORecursiveLockHaveLock(startup) ||
        !c || c->startup!=startup || c->uncertain || !c->hardwareHeld) return false;
    if (!c->hardware.drop()) {c->uncertain=true;return false;}
    c->hardwareHeld=false;
    return true;
}

// Pineapple-v2 sorts the codec table descending; resources_ext applies the
// x3 ratio to the source clock only. XNU uses the vendor's direct CCF path.
IOReturn NativeClockRoot::setIrisStartupRate26(IORecursiveLock *startup, int32_t &raw,
                                              uint64_t &ccfRate)
{
    raw=INT32_MIN;
    ccfRate=0;
    auto *c=irisControllerClocks_;
    if (!NativeClockFirmwareNamespace::normal() || !startup || IORecursiveLockHaveLock(startup) ||
        !c || c->startup!=startup || !c->ready || c->uncertain || !c->hardwareHeld ||
        !c->rateUser || !c->rateCore) return kIOReturnNotReady;
    auto *setter=::new(static_cast<void *>(c->setterStorage)) NativeCcfSetRate(c->rateUser->rate,registry_.framework_);
    constexpr uint64_t request=UINT64_C(533333333)*3;
    c->rateResult=setter->setRateActual(request);
    const auto &r=c->rateResult;
    if (r.source_return_available) raw=r.source_return;
    if (r.assessment!=RateApplicationAssessment::SourceReturned || !r.source_return_available ||
        (raw && r.preparation.new_rates_ready)) {
        c->uncertain=true;
        return kIOReturnNotReady;
    }
    setter->~NativeCcfSetRate();
    auto *prepare=registry_.framework_.prepare_gate;
    IORecursiveLockLock(prepare);
    const bool usable=c->rateCore->parent && !c->rateCore->orphan && c->rateCore->prepare_count && c->rateCore->rate;
    if (usable) ccfRate=c->rateCore->rate;
    IORecursiveLockUnlock(prepare);
    if (!usable) {c->uncertain=true;return kIOReturnNotReady;}
    // Iris33 continues on a returned scaling error. Only an intact old CCF
    // rate and a refusal before PRE/rail changes admit that path here.
    return kIOReturnSuccess;
}
