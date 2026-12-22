// SPDX-License-Identifier: BSD-2-Clause-Patent
// Included inside the ADSP transport namespace. Only the worker owns QMP,
// TCS and boot sequencing. The copy thread borrows the firmware cache exclusively.
#include "ZornMpssIpaOwner.inc"

#ifdef ZORN_MPSS_IPA_TABLES
namespace IpaOwner {
Image firmware;
IpaCaps hardware;
GsiPlan plan;
GsiSetup channels;
struct GsiAp {
    Window mmio;
    uint32_t read(unsigned at) { return rd(mmio,at); }
    void write(unsigned at,uint32_t value) { wr(mmio,at,value); }
    void delay() { IODelay(100); }
    void sync(const void *p,unsigned n) { cleanToPoc(p,n); }
    bool healthy() {
        return !faulted() && gIpaClockHeld && !gIccUncertain &&
               read(0x25000) == 1 && !(read(0x25200)&1) && !read(0x25240);
    }
} gsi;
#include "ZornMpssIpaSetup.inc"
bool keepVotes, commandsReady;
}
#endif

void readIpaCaps(ZornMpss::IpaIdentity smem) {
    if (!gIpaClockHeld || gIccUncertain || gCpuDdr.mode != Bandwidth::Crypto) return;
    Window regs = {};
    if (!mapWindow(regs,ZornMpss::ipaConfig,0x4000)) {
        unmap(regs);
        mpssLog("K80 MPSS ipa config map failed\n");
        return;
    }
    const uint32_t size = rd(regs,ZornMpss::ipaSharedSize);
    const uint32_t flavor = rd(regs,ZornMpss::ipaFlavor);
    unmap(regs);
    ZornMpss::IpaCaps caps = {};
    const bool ok = ZornMpss::ipaCapabilities(flavor,size,caps);
    mpssLog("K80 MPSS ipa caps=%u tx=%u rx=%u+%u offset=%x size=%x ref=%u\n",
            unsigned(ok),caps.tx,caps.rxBase,caps.rx,caps.offset,caps.bytes,unsigned(caps.fitsReference()));
#ifdef ZORN_MPSS_IPA_TABLES
    if (ok && caps.fitsReference()) {
        IpaOwner::hardware = caps;
        IpaOwner::start(smem);
    }
#else
    (void)smem;
#endif
}

int gModemMaster = -1;
int createModemEdge(ZornMpss::IpaIdentity &smem) {
    int ro = 0;
    const bool ipa = PE_parse_boot_argn("zmro", &ro, sizeof(ro)) && (ro == 1 || ro == 2);
    ZornMpss::IpaTable table = {};
    if (!lockSmem()) return -16;
    QcomSmemPartition part = {};
    int rc = qcom_smem_partition(&gSmem, 0, kMpssPid, &part);
    uint32_t at = 0, bytes = 0;
    if (!rc) {
        // A previously populated remote item may belong to a live modem.
        int found = qcom_smem_find(&gSmem, &part, kMpssIn, &at, &bytes);
        if (found != QcomSmemMissing) rc = found ? found : -16;
    }
    const uint16_t ids[] = {kMpssOut, kItemGlinkDesc, kItemGlinkTx};
    const uint32_t sizes[] = {QCOM_SMP2P_ITEM_BYTES, 32, kGlinkFifo};
    uint32_t offsets[3] = {};
    for (unsigned i = 0; !rc && i < 3; ++i) {
        rc = qcom_smem_alloc(&gSmem, &part, ids[i], sizes[i]);
        if (rc == QcomSmemExists) rc = 0;
        if (!rc) rc = qcom_smem_find(&gSmem, &part, ids[i], &offsets[i], &bytes);
        if (!rc && ((offsets[i] & 3) || bytes < sizes[i])) rc = -22;
    }
    if (!rc) {
        auto *out = reinterpret_cast<volatile uint32_t *>(gSmemW.va + offsets[0]);
        qcom_smp2p_init_out(&gModemState, out, 0, kMpssPid);
        gModemMaster = qcom_smp2p_add_entry(&gModemState, "master-kernel");
        // pineapple.dtsi has a separate IPA entry. Leave its state clear
        // until the IPA owner can report the actual clock state.
        gModemIpa = qcom_smp2p_add_entry(&gModemState, "ipa");
        if (gModemMaster < 0 || gModemIpa < 0) rc = -22;
        // Reset AP-owned TX head and RX tail only.
        wr(gSmemW, offsets[1] + 4, 0);
        wr(gSmemW, offsets[1] + 8, 0);
        __asm__ volatile("dsb sy" ::: "memory");
    }
    const bool reserve = !rc && ipa;
    if (reserve) rc = ZornMpss::reserveIpaTable(gSmem, part, kGlinkFifo, table);
    unlockSmem();
    if (reserve && !rc) smem = ZornMpss::ipaSmemPages(part,table);
    if (reserve) mpssLog("K80 MPSS ipa table rc=%d new=%u free=%u\n",
                         rc,unsigned(table.created),table.remaining);
    return rc;
}

struct MpssCopy {
    Image *image;
    const MpssRegion *region;
    int cancel, result;
    bool finished;
    const char *failure;
};
constexpr uint32_t kEvMpssCopy = 128;

void copyMpssSegments(void *arg, wait_result_t) {
    auto &job = *static_cast<MpssCopy *>(arg);
    job.result = loadSegments(*job.image, job.region->base, job.region->capacity, &job.cancel, &job.failure);
    // The owner can release the image and stack job as soon as it sees finished.
    __atomic_store_n(&job.finished, true, __ATOMIC_RELEASE);
    wake(kEvMpssCopy);
    thread_terminate(current_thread());
}

int copyWhileServingAudio(Image &image, const MpssRegion &region) {
    MpssCopy job = {&image, &region, 0, 0, false, nullptr};
    uint64_t deadline = 0;
    clock_interval_to_deadline(30000, kMillisecondScale, &deadline);
    thread_t worker = THREAD_NULL;
    if (kernel_thread_start(copyMpssSegments, &job, &worker) != KERN_SUCCESS) {
        mpssLog("K80 MPSS copy pas=%u failed=thread\n", region.pas);
        return -12;
    }
    thread_deallocate(worker);
    int stop = 0;
    while (!__atomic_load_n(&job.finished, __ATOMIC_ACQUIRE)) {
        const uint32_t events = waitEvents(10);
        service(events | kEvGlink | kEvSend);
        if (stop) continue;
        if (((gSlave | gModemSlave) & kFatal) || gGlink.broken) stop = -5;
        else if (mach_absolute_time() >= deadline) stop = -60;
        // Never free the image while a synchronous UFS read is in flight.
        if (stop) __atomic_store_n(&job.cancel, stop, __ATOMIC_RELEASE);
    }
    if (((gSlave | gModemSlave) & kFatal) || gGlink.broken) return -5;
    if (job.failure) mpssLog("K80 MPSS copy pas=%u failed=%s\n", region.pas, job.failure);
    return stop ? stop : job.result;
}

int loadModemImage(Image &image, const MpssRegion &region) {
    if (!image.prepared || !image.meta || image.submitted) return -22;
    int rc = authenticateHeader(image, region.pas, region.base);
    if (!rc) rc = copyWhileServingAudio(image, region);
    return rc;
}

int resetModemImage(const MpssRegion &region) {
    const auto r = scm(QCOM_SCM_PAS_AUTH_AND_RESET, qcom_scm_args(1, 0, 0, 0),
                       region.pas, 0, 0);
    if (scmOk(r)) return 0;
    mpssLog("K80 MPSS reset pas=%u rc=%lld/%llu pending=%u\n", region.pas,
            (long long)r.x0, (unsigned long long)r.x1, unsigned(scmPending));
    return -3;
}

#ifdef ZORN_MPSS_IPA_TABLES
namespace IpaOwner {
int bootFirmware() {
    if (routes.phase != IpaRoutes::Attached || faulted() || scmPending ||
        !gIpaClockHeld || gIccUncertain || gCpuDdr.mode != Bandwidth::Crypto) return -EBUSY;
    int rc = prepareMpss(firmware,kIpaGsi);
    if (!rc) rc = loadModemImage(firmware,kIpaGsi);
    zorn26_ipa_tail_close();
    if (!rc && !faulted()) rc = resetModemImage(kIpaGsi);
    release(firmware);
    if (rc || faulted()) return rc ? rc : -EIO;
    if (!mapWindow(gsi.mmio,gsiApPage-0x24000,0x28000)) return -ENOMEM;
    auto readAp = [](unsigned at) { return gsi.read(0x24000+at); };
    const bool valid = planGsi(true,hardware,gsiRingBase,gsiRingBase+gsiRingBytes,readAp,plan);
    mpssLog("K80 MPSS gsi status=%x hw=%x/%x plan=%u\n",
            readAp(gsiStatus),readAp(gsiHwParam2),readAp(gsiHwParam4),unsigned(valid));
    if (!valid || faulted()) return -EIO;
    // Linux gsi_irq_setup/gsi_setup: AP EE only. ERROR_LOG has no defined
    // reset value. Never erase a reported global error or an active context.
    const auto global = gsi.read(0x25200);
    mpssLog("K80 MPSS gsi initial global=%x log=%x irq=%x/%x\n",
            global,gsi.read(0x25240),gsi.read(0x25090),gsi.read(0x2509c));
    if (global&1) return -EIO;
    for (unsigned i=0; i<4; ++i) {
        const auto ch = GsiSetup::state(gsi,false,gsiChannels[i].channel);
        const auto ev = GsiSetup::state(gsi,true,i);
        if (ch || ev) {
            mpssLog("K80 MPSS gsi occupied pair=%u ch=%u ev=%u\n",i,ch,ev);
            return -EBUSY;
        }
    }
    gsi.write(0x25220,1);
    const unsigned masks[] = {0x25088,0x25094,0x250a0,0x25204,0x250ac,0xc01c,0xc028,0x25210};
    for (auto at : masks) gsi.write(at,0);
    gsi.write(0x25240,0);
    const bool configured = channels.setup(gsi,plan);
    mpssLog("K80 MPSS gsi pairs=%u phase=%u event=%u id=%u state=%u err=%x\n",
            channels.pairs,unsigned(channels.phase),unsigned(channels.event),channels.lastId,
            channels.lastState,gsi.read(0x25240));
    if (!configured) return -EIO;
    const int setup = commandSetup();
    mpssLog("K80 MPSS ipa commands=%d started=%u state=%u err=%x\n",
            setup,unsigned(commandStarted),channels.lastState,gsi.read(0x25240));
    commandsReady = setup == 0;
    return setup;
}
}
#endif

enum class ModemLoad { Off, Pending, On };
int modemLoadState(ModemLoad &state, bool enable) {
    if (state != (enable ? ModemLoad::Off : ModemLoad::On) ||
        gQmp.state != QcomQmpOpen) return -16;
    const char *msg = enable ? "{class: image, res: load_state, name: modem, val: on}"
                             : "{class: image, res: load_state, name: modem, val: off}";
    state = ModemLoad::Pending;
    if (qcom_qmp_send(&gQmp, msg) != QcomQmpSending) return -16;
    if (!waitUntil(1000, [] { return qcom_qmp_step(&gQmp) == QcomQmpOpen; })) return -60;
    state = enable ? ModemLoad::On : ModemLoad::Off;
    return 0;
}

// ADSP worker only. Keep PIL bandwidth until ready and bus bandwidth
// until the modem's SMP2P handover, which may arrive in either order.
bool gAwaitModemHandover;
unsigned gHandoverAttempts;
int startMpss(Image &dtb, Image &modem, const char *&step, bool &resetAttempted,
              ModemLoad &load) {
    step = "resources";
    if (!gMpssPowerReady || !gProxyHeld || gQmp.state != QcomQmpOpen ||
        !mpssOutsideKernelRam()) return -16;
    step = "dtb-open";
    int rc = prepareMpss(dtb, kModemDtb);
    if (rc) return rc;
    step = "modem-open";
    if ((rc = prepareMpss(modem, kModem))) return rc;
    step = "icc";
    if ((rc = setModemBandwidth(Bandwidth::Crypto))) return rc;
    step = "smem";
    ZornMpss::IpaIdentity smem = {};
    if ((rc = createModemEdge(smem))) return rc;
    step = "rmtfs";
    if ((rc = ModemStorage::prepare())) return rc;
    step = "dtb-load";
    if ((rc = loadModemImage(dtb, kModemDtb))) return rc;
    step = "dsm";
    if ((rc = mpssDsm(true))) return rc;
    ring(kMpssClient, QCOM_IPCC_SIGNAL_SMP2P);
    step = "aop";
    if ((rc = modemLoadState(load, true))) return rc;
    step = "rails";
    // ADSP already holds XO at level 3 for the worker lifetime.
    if (gMpssPower.address[0] != gXo.address || gMpssPower.value[0] > 3) return -16;
    if ((rc = submitRails(gMpssPower.address + 1, gMpssPower.value + 1, 2))) return rc;
    if (gStorageOwner == DsmOwner::Modem && gIpaPower.address) {
        step = "ipa-clock";
        if ((rc = setIpaClock(true))) return rc;
        readIpaCaps(smem);
#ifdef ZORN_MPSS_IPA_TABLES
        step = "ipa-firmware";
        int ipaRc = IpaOwner::bootFirmware();
        mpssLog("K80 MPSS ipa firmware=%d pending=%u\n",ipaRc,unsigned(scmPending));
        if (scmPending || IpaOwner::faulted() ||
            (ipaRc && IpaOwner::firmware.submitted)) return -EIO;
#endif
    }
    step = "dtb-reset";
    if ((rc = resetModemImage(kModemDtb))) return rc;
    step = "modem-load";
    if ((rc = loadModemImage(modem, kModem))) return rc;
    step = "modem-reset";
    resetAttempted = true;
    if ((rc = resetModemImage(kModem))) return rc;
    step = "ready";
    observeMpss();
    if (!waitUntil(5000, [] {return (gModemSlave & (kFatal | kReady)) != 0;})) {
        observeMpss();
        if (!(gModemSlave & (kFatal | kReady))) return -60;
    }
    if (gModemSlave & kFatal) return -5;
    step = "icc-ready";
    gAwaitModemHandover = !(gModemSlave & kHandover);
    rc = setModemBandwidth(gAwaitModemHandover ? Bandwidth::Bus : afterHandover());
    // A busy slot before the first write leaves the higher vote intact.
    // Keep serving the live modem and retry release after handover.
    if (rc == -16 && !gIccUncertain) {
        gAwaitModemHandover = true;
        return 0;
    }
    if (rc) gAwaitModemHandover = false;
    return rc;
}

bool closeModemPas(Image &image, const MpssRegion &region, bool afterStop = false) {
    if (!image.submitted) return true;
    if (!image.pasInitialized || scmPending) return false;
    // pineapple_mpss_resource.free_after_auth_reset selects the Xiaomi
    // shutdown retry policy for the main image only. Keep servicing LPASS.
    const unsigned limit = afterStop && region.pas == kModem.pas ? 51 : 1;
    uint64_t deadline = 0;
    if (limit > 1) clock_interval_to_deadline(5000, kMillisecondScale, &deadline);
    unsigned attempts = 0;
    ScmResult result = {};
    do {
        if (attempts) waitUntil(100, [] { return (gSlave & kFatal) || gGlink.broken; });
        if (attempts && ((gSlave & kFatal) || gGlink.broken || mach_absolute_time() >= deadline)) break;
        result = scm(QCOM_SCM_PAS_SHUTDOWN, qcom_scm_args(1, 0, 0, 0), region.pas, 0, 0);
        ++attempts;
        if (attempts == 1 && !scmOk(result) && limit > 1)
            mpssLog("K80 MPSS shutdown first=%llx/%llx\n",
                    (unsigned long long)result.x0, (unsigned long long)result.x1);
    } while (!scmOk(result) && !scmPending && attempts < limit);
    mpssLog("K80 MPSS unwind pas=%u rc=%lld/%llu attempts=%u\n", region.pas,
            (long long)result.x0, (unsigned long long)result.x1, attempts);
    if (!scmOk(result)) return false;
    image.submitted = image.pasInitialized = false;
    return true;
}

#ifdef ZORN_MPSS_IPA_TABLES
namespace IpaOwner {
// Stop the AP channel and PAS before removing DMA
// translations. On uncertainty leave both the tables and power votes live.
void finish() {
    ZornPdp::stop();
    keepVotes = true;
    if (running && !gsi.healthy()) return;
    if (running & (1u<<1)) defaultRoute(0);
    constexpr unsigned order[] = {2,3,1};
    for (unsigned i : order) {
        if (!(running & (1u<<i))) continue;
        if (!channels.transition(gsi,i,2)) return;
        // An active RX aggregate requires special draining before reset.
        // Preserve the DMA mappings if the channel has not quiesced.
        if (!gsiChannels[i].tx && (rd(config,0x120)&(1u<<gsiChannels[i].pipe))) return;
        if (!channels.transition(gsi,i,9)) return;
        running &= ~(1u<<i);
    }
    if (commandStarted && channels.phase == GsiSetup::Configured &&
        channels.transition(gsi,0,2) && channels.transition(gsi,0,9))
        commandStarted = false;
    if (channels.phase == GsiSetup::Configured && !commandStarted)
        mpssLog("K80 MPSS gsi released=%u\n",unsigned(channels.releaseUnused(gsi)));
    if (!closeModemPas(firmware,kIpaGsi)) return;
    unmap(gsi.mmio);
    unmap(config);
    release(firmware);
    keepVotes = stop() != 0;
}
}
#endif
Bandwidth shutdownBandwidth() {
#ifdef ZORN_MPSS_IPA_TABLES
    if (IpaOwner::keepVotes) return Bandwidth::Ipa;
#endif
    return Bandwidth::Off;
}

// Only the worker touches this session. A diagnostic stop is armed after
// READY, independent of whether the subsequent IPCRTR channel opens.
struct ModemSession {
    Image dtb, modem;
    ModemLoad load;
    uint64_t stopDeadline;
    unsigned stopDelayMs;
};
ModemSession gSession;

bool requestSysmonStop() {
    auto *l = ModemRouter::link;
    if (!l) return false;
    const auto &f=l->files;
    mpssLog("K80 MPSS tftp blocks=%u readsFromDisk=%u peerEnds=%u peerErrors=%u\n",
            f.blocks,f.fills,f.peerEnds,f.peerErrors);
    mpssLog("K80 MPSS tftp retries=%u unexpected=%u failedSend=%u\n",
            f.retries,f.unexpected,f.failedSend);
    const auto &d=l->diag;
    mpssLog("K80 MPSS diag control=%u domains=%u frames=%u bad=%u RF=%u boot=%u FS=%u MCFG=%u CM=%u\n",
            d.control,d.domains,d.frames,d.invalid,d.errors[1],d.errors[2],d.errors[3],d.errors[4],d.errors[5]);
    mpssLog("K80 MPSS qrtr rx=%u tx=%u bad=%u loc=%u servers=%u ids=%x/%x/%x/%x\n",
            l->router.rx_packets, l->router.tx_packets, l->unsupported, l->locatorAnswers,
            l->announcements, l->announced[0], l->announced[1], l->announced[2], l->announced[3]);
    mpssLog("K80 MPSS route channel=%u kinds=%x resume=%u handled=%u other=%u\n",
            ModemRouter::channelClass(l->glink), l->locatorKinds, l->router.resumes_sent,
            l->clientHandled, l->clientOther);
    mpssLog("K80 MPSS glink unknown=%u dropped=%u pending=%u locMiss=%u heapQuery=%u denied=%u\n",
            l->glink.unknown_opens, l->glink.dropped, l->pending, l->locatorMisses,
            l->sizeQueries, l->heapDenied);
#ifdef ZORN_MPSS_IPA_TABLES
    if (IpaOwner::running) IpaOwner::packetStats();
#endif
    if (l->storage)
        mpssLog("K80 MPSS ipa registered=%u notifications=%u\n",
                l->ipaRegistrations, l->ipaNotifications);
    if (l->storage)
        mpssLog("K80 MPSS tftp reads=%u writes=%u scanSent=%u\n", l->fileReads,
                l->fileWrites, unsigned(l->scanSent));
    mpssLog("K80 MPSS sysmon indications=%u health reg=%u sent=%u done=%u\n",
            l->powerIndications,l->healthRegistrations,unsigned(l->healthSent),unsigned(l->healthDone));
    // r412's SSCTL acknowledged the request then asserted fatal with
    // only SSCTL and SERVREG up. Use the SMP2P path during early boot.
    // r441-r443: SSCTL did not complete. Keep the router alive while
    // requesting the documented SMP2P stop on the read-only storage path.
    if (!l->services || l->storage) return false;
    if (!l->channel->up || l->glink.broken || (gModemSlave & (kFatal | 0x80)) ||
        !ModemRouter::requestShutdown(*l)) return false;
    ModemRouter::service();
    auto &s = l->shutdown;
    waitUntil(5000, [&] { return s.request.done || !s.request.port || (gModemSlave & kFatal); });
    if (s.accepted)
        waitUntil(10000, [&] { return s.ready || (gModemSlave & (kFatal | 0x80)); });
    mpssLog("K80 MPSS ssctl sent=%u accepted=%u ready=%u slave=%x\n", s.request.attempts,
            unsigned(s.accepted), unsigned(s.ready), gModemSlave);
    return s.accepted && (s.ready || (gModemSlave & 0x80));
}

int stopMpss(const char *&step, bool sysmon) {
    constexpr uint32_t request = 1u, ack = 1u << 3;
    step = "stop-request";
    if (!observeMpss() || gModemMaster < 0 || !gModemState.in || (gModemSlave & kFatal) ||
        (!sysmon && (gModemSlave & ack)) ||
        gSession.load != ModemLoad::On || gDsmOwner != DsmOwner::Modem ||
        !gSession.modem.pasInitialized || !gSession.dtb.pasInitialized ||
        gIccUncertain) return -16;
    if (!sysmon) {
        if (!qcom_smp2p_update(&gModemState, gModemMaster, request, request)) return -16;
        ring(kMpssClient, QCOM_IPCC_SIGNAL_SMP2P);
        step = "stop-ack";
        waitUntil(5000, [=] { return (gModemSlave & (ack | kFatal)) != 0; });
        if (!(gModemSlave & (ack | kFatal))) observeMpss();
        if (qcom_smp2p_update(&gModemState, gModemMaster, request, 0))
            ring(kMpssClient, QCOM_IPCC_SIGNAL_SMP2P);
        if (gModemSlave & kFatal) return -5;
        if (!(gModemSlave & ack)) return -60;
    }

    if (scmPending) return -16;
    step = "stop-icc";
    int rc = setModemBandwidth(Bandwidth::Crypto);
    if (rc) return rc;
    step = "stop-pas";
    if (!closeModemPas(gSession.modem, kModem, true) ||
        !closeModemPas(gSession.dtb, kModemDtb)) return -5;
    release(gSession.modem);
    release(gSession.dtb);
    gModemState = {};
#ifdef ZORN_MPSS_IPA_TABLES
    // The modem owns the microcontroller after INIT_DRIVER. Keep its
    // translations and clock until the remote has actually stopped.
    IpaOwner::finish();
#endif
    step = "stop-ddr";
    if ((rc = setModemBandwidth(shutdownBandwidth()))) return rc;
    step = "stop-aop";
    if ((rc = modemLoadState(gSession.load, false))) return rc;
    step = "stop-dsm";
    return mpssDsm(true, true);
}

void serviceModemStop() {
    // READY can arrive after a failed or timed-out reset. Only permit the
    // stop handshake in that case, never bring up the router on error.
    if (gSession.stopDelayMs && (gModemSlave & kReady)) {
        clock_interval_to_deadline(gSession.stopDelayMs, kMillisecondScale, &gSession.stopDeadline);
        gSession.stopDelayMs = 0;
        mpssLog("K80 MPSS timed stop armed slave=%x\n", gModemSlave);
    }
    if (!gSession.stopDeadline || mach_absolute_time() < gSession.stopDeadline) return;
    gSession.stopDeadline = 0;
    gAwaitModemHandover = false;
    const bool sysmon = requestSysmonStop();
    const char *step = nullptr;
    if (auto *link=ModemRouter::link) {
        link->stopping=true;
        // Retire the private copies before requesting SMP2P shutdown.
        // The remote can drop the transport before PAS shutdown returns.
        // The shared window is still modem-owned until DSM reclaim.
        if (link->storage && link->storage->shadowSource) {
            ModemStorage::discardSnapshots();
            if (link->files.ram) {
                bzero(link->files.ram,ZornMpss::Tftp::limit);
                IOFree(link->files.ram,ZornMpss::Tftp::limit);
                link->files.ram=nullptr;
            }
            bzero(&link->files,sizeof(link->files));
            mpssLog("K80 MPSS private snapshots cleared\n");
        }
    }
    int rc = stopMpss(step, sysmon);
    // No callbacks hold the link outside this worker.
    if (auto *link = ModemRouter::link) {
        if (link->storage)
            mpssLog("K80 MPSS RMTFS requests=%u rejected=%u replies=%u\n",
                    link->requests, link->rejected, link->replies);
        ModemRouter::link = nullptr;
        if (link->files.ram) {
            bzero(link->files.ram,ZornMpss::Tftp::limit);
            IOFree(link->files.ram,ZornMpss::Tftp::limit);
        }
        bzero(link,sizeof(*link));
        IOFree(link, sizeof(*link));
    }
    ModemStorage::finish(!rc);
    mpssLog("K80 MPSS stop step=%s rc=%d slave=%x dsm=%u\n",
            step, rc, gModemSlave, unsigned(gDsmOwner));
}

void bootMpss() {
    Image &dtb = gSession.dtb, &modem = gSession.modem;
    const char *step = "begin";
    bool resetAttempted = false;
    ModemLoad &load = gSession.load;
    int rc = startMpss(dtb, modem, step, resetAttempted, load);
    // A reset attempt can leave a live remote. It needs a separate stop
    // handshake. Before that boundary unwind only known PAS sessions.
#ifdef ZORN_MPSS_IPA_TABLES
    if (rc && !resetAttempted) IpaOwner::finish();
#endif
    if (rc && !resetAttempted && !scmPending) {
        // Match adsp_stop ordering. Never invert a partial DSM assignment
        // or an AOP request whose acknowledgement has not arrived.
        bool stopped = closeModemPas(modem, kModem) && closeModemPas(dtb, kModemDtb);
        if (stopped && gDsmOwner == DsmOwner::Modem && !scmPending) {
            int cleanup = load == ModemLoad::Off ? 0 : modemLoadState(load, false);
            if (!cleanup) cleanup = mpssDsm(true, true);
            mpssLog("K80 MPSS unwind load=%u dsm=%u rc=%d\n",
                    (unsigned)load, (unsigned)gDsmOwner, cleanup);
        }
        if (stopped && !scmPending && !gIccUncertain &&
            (gDsmOwner == DsmOwner::Initial || gDsmOwner == DsmOwner::Reclaimed) &&
            gCpuDdr.mode != Bandwidth::Off) setModemBandwidth(shutdownBandwidth());
    }
    if (rc && !resetAttempted) ModemStorage::finish(!scmPending && !modem.submitted && !dtb.submitted);
    release(modem);
    release(dtb);
    if (resetAttempted) {
        int seconds = 0;
        if (PE_parse_boot_argn("zmstop", &seconds, sizeof(seconds)) && seconds > 0 && seconds <= 3600)
            gSession.stopDelayMs = unsigned(seconds) * 1000;
    }
    if (!rc) {
        step = "ipcrtr-init";
        rc = ModemRouter::start();
#ifdef ZORN_MPSS_IPA_TABLES
        if (!rc && IpaOwner::commandsReady && IpaOwner::gsi.healthy()) {
            auto &link = *ModemRouter::link;
            link.ipaInit = [](uint8_t *out,unsigned room,uint16_t txn) -> unsigned {
                return ZornMpss::ipaInitDriver(out,room,txn,IpaOwner::hardware);
            };
            link.ipaComplete = [](uint8_t *out,unsigned room,uint16_t txn) -> unsigned {
                return ci_init_complete_ind(out,room,txn);
            };
        }
#endif
        if (!rc) ModemRouter::service();
    }
    // Late READY can still lead to an acknowledged stop. Keep the mapping
    // for scrubbing after reclaim, but discard all private data immediately.
    if (rc && resetAttempted) ModemStorage::discardSnapshots();
    mpssLog("K80 MPSS boot step=%s rc=%d slave=%x\n", step, rc, gModemSlave);
}
