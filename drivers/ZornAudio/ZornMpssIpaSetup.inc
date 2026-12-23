// SPDX-License-Identifier: BSD-2-Clause-Patent
// Included inside IpaOwner. AP-owned endpoints only. Physical DMA
// pages are owned by the worker from attach through PAS shutdown.
static_assert(IpaCommands::bytes == ipaCommandBytes,"IPA immediate command pool");
bool commandStarted;
Window config;

void programResources() {
    // Linux ipa_data-v5.5.c and ipa_resource_config_common. Two groups
    // per register, each with an 6-bit minimum and maximum field.
    constexpr uint32_t src[][3] = {
        {0x0a040903,0,0x3f003f01}, {0x0c0c0909,0,0x0a0a},
        {0x18180909,0,0x1414}, {0x3f003f00,0,0x3f003f01},
        {0x10101616,0,0x1010}
    };
    constexpr uint32_t dst[][4] = {
        {0x05050606,0,0,0x2727}, {0x03000300,0,0,0}, {0x3f003f00,0,0,0}
    };
    // IPA 5.5 Qtime, 19.2 MHz XO divided by 192. Timer 0 ticks at 100 us.
    wr(config,0x4b0,0);
    wr(config,0x4ac,(14<<8)|(24<<16));
    wr(config,0x4b4,3|(4<<3)|(5<<6)|(5<<9));
    wr(config,0x4b0,191);
    wr(config,0x4b0,(1u<<31)|191);
    wr(config,0x70,0);
    wr(config,0x74,0x8c);
    for (unsigned i = 0; i < 5; ++i)
        for (unsigned j = 0; j < 3; ++j) wr(config,0x500+i*32+j*4,src[i][j]);
    for (unsigned i = 0; i < 3; ++i)
        for (unsigned j = 0; j < 4; ++j) wr(config,0x600+i*32+j*4,dst[i][j]);
}

bool execute(unsigned end,unsigned event,uint8_t *events) {
    const auto &r = plan.rings[0];
    constexpr auto ch = gsiChannels[0].channel;
    if (!gsi.healthy() || gsi.read(0x1c010) != r.event+16*event) return false;
    __asm__ volatile("dsb sy" ::: "memory");
    gsi.write(0x24000+8*ch,r.tre+end*16);
    for (unsigned poll = 0; poll < 100; ++poll) {
        IODelay(100);
        if (!gsi.healthy()) return false;
        const auto head = gsi.read(0x1c010);
        if (head == r.event+16*event) continue;
        if (head != r.event+16*(event+1)) return false;
        const auto *ev = events+16*event;
        cleanToPoc(ev,16);
        if (cic_rd64(ev) != r.tre+(end-1)*16 || cic_event_chid(ev) != ch ||
            cic_event_code(ev) != 2) {
            mpssLog("K80 MPSS gsi completion channel=%u code=%u\n",cic_event_chid(ev),cic_event_code(ev));
            return false;
        }
        gsi.write(0x24800,r.event+16*event);
        return true;
    }
    mpssLog("K80 MPSS gsi timeout end=%u rp=%x irq=%x global=%x fault=%u\n",
            end,gsi.read(0x1c010),gsi.read(0x250a8),gsi.read(0x25200),unsigned(faulted()));
    return false;
}

PacketRing<1> lan;
PacketRing<2> uplink;
PacketRing<3> downlink;
static_assert(downlink.offset+downlink.bytes == uplink.offset &&
              uplink.offset+uplink.bytes == lan.offset &&
              lan.offset+lan.bytes == ipaDmaBytes,"packet pool layout");
unsigned running, received, malformed;
bool packetAttempted, packetFailed;
#ifdef ZORN_QCOM_BASEBAND
void (*ccReceiver)(uint32_t, const uint8_t *, uint32_t, uint32_t);

int ccDataSend(uint32_t mux, const uint8_t *ip, uint32_t length) {
    if (!ModemRouter::link || !ModemRouter::ccDataAllowed(*ModemRouter::link, mach_absolute_time()) ||
        !pool || !config.va || !(running & (1u<<2)) || packetFailed || !gsi.healthy() ||
        mux < 1 || mux > 4 || !ip || !length) return -ENETDOWN;
    if (uplink.outstanding() >= uplink.slots) return -EBUSY;
    auto *dma = static_cast<uint8_t *>(pool->getBytesNoCopy())+ipaRingsOffset;
    if (!uplink.post(gsi,plan,dma,ip,length,static_cast<uint8_t>(mux))) return -EIO;
    if (uplink.posted == 1) mpssLog("K80 MPSS cc first TX mux=%u bytes=%u\n", mux, length);
    return 0;
}

#endif

// Linux ipa_setup(): configure all AP pipes before exposing IPA to MPSS.
// AP_LAN_RX has status records and four-byte padding, never QMAP.
void programPacketEndpoints() {
    constexpr unsigned exception=0x1000+128*gsiChannels[1].pipe;
    wr(config,exception+8,0); wr(config,exception+16,0);
    wr(config,exception+20,2<<10); wr(config,exception+24,0);
    wr(config,exception+36,1|(4<<2)|(5<<5)|(5<<12));
    wr(config,exception+44,0); wr(config,exception+56,0); wr(config,exception+64,1);
    constexpr unsigned tx=0x1000+128*gsiChannels[2].pipe, rx=0x1000+128*gsiChannels[3].pipe;
    // Inline checksum metadata follows the four-byte MAP header.
    wr(config,tx+8,2|(1<<3)); wr(config,tx+12,0);
    wr(config,tx+16,8|(1<<6)); wr(config,tx+20,1);
    wr(config,tx+32,0); wr(config,tx+36,0); wr(config,tx+52,0);
    wr(config,tx+56,0); wr(config,tx+60,4); wr(config,tx+64,1|(modemWanConsumer<<1));
    wr(config,rx+8,2);
    wr(config,rx+16,8|(1<<6)|(1<<7)|(1<<19)|(2<<20));
    wr(config,rx+20,11); wr(config,rx+24,0xff000000);
    // Soft 5 KiB threshold, 500 us, close on EOF. 8 KiB per TRE.
    wr(config,rx+36,1|(4<<2)|(5<<5)|(5<<12)|(1<<23));
    wr(config,rx+44,0); wr(config,rx+56,1); wr(config,rx+64,0);
}

void defaultRoute(unsigned pipe) {
    wr(config,0x54,(1u<<27)|(1u<<26)|(pipe<<8)|pipe);
}

bool startPacketChannel(unsigned index) {
    if (!channels.transition(gsi,index,1)) {
        mpssLog("K80 MPSS GSI start failed pair=%u state=%u fault=%u\n",
                index,channels.lastState,unsigned(faulted()));
        return false;
    }
    running |= 1u<<index;
    return true;
}

int commandSetup() {
    if (!pool || !gsi.healthy() || channels.phase != GsiSetup::Configured ||
        !mapWindow(config,ipaConfig,0x4000)) return -EIO;
    auto *dma = static_cast<uint8_t *>(pool->getBytesNoCopy())+ipaRingsOffset;
    auto *events = dma+(plan.rings[0].event-gsiRingBase);
    if (!IpaCommands::build(dma+gsiRingBytes,ipaCommandBytes,dma,plan.rings[0].bytes)) return -EINVAL;
    cleanToPoc(dma,ipaDmaBytes);
    programResources();
    programPacketEndpoints();
    constexpr unsigned cmd = 0x1000+14*128;
    const unsigned zero[] = {8,12,16,20,36,52,56,60,64};
    for (auto off : zero) wr(config,cmd+off,0);
    wr(config,cmd+32,3u|(16u<<4)); // DMA to AP LAN
    if (rd(config,cmd+32) != 0x103 || !channels.transition(gsi,0,1)) return -EIO;
    commandStarted = true;
    if (!execute(IpaCommands::headerCount,0,events)) return -ETIMEDOUT;
    wr(config,0x478,0x1b40);
    if (!execute(IpaCommands::count,1,events)) return -ETIMEDOUT;
    if (!startPacketChannel(1) || !lan.replenish(gsi,plan,dma)) return -EIO;
    defaultRoute(gsiChannels[1].pipe);
    return 0;
}

void packetStats() {
    if (faulted()) reportFault();
    mpssLog("K80 MPSS data active=%x tx=%u/%u rx=%u ip=%u malformed=%u lan=%u fault=%u\n",
            running,uplink.completed,uplink.posted,downlink.completed,received,malformed,
            lan.completed,unsigned(faulted()));
}

void failPackets() {
    packetFailed=true;
    packetStats();
    if (ZornPdp::device) ZornPdp::stop();
}

void servicePackets(ModemRouter::Link &l) {
    if (!pool || !config.va || !(running & (1u<<1)) || packetFailed) return;
    if (!gsi.healthy()) return failPackets();
    auto *dma = static_cast<uint8_t *>(pool->getBytesNoCopy())+ipaRingsOffset;
    if (!lan.poll(gsi,plan,dma,[](const uint8_t *,unsigned){}) ||
        !lan.replenish(gsi,plan,dma)) return failPackets();
#ifdef ZORN_QCOM_BASEBAND
    if (l.owner == ModemRouter::DataOwner::CommCenter) {
        if (l.ipaReady && !(running & (1u<<2))) {
            if (!startPacketChannel(3) || !downlink.replenish(gsi,plan,dma) ||
                !startPacketChannel(2)) return failPackets();
            mpssLog("K80 MPSS cc data channels active rx=%u lan=%u\n",downlink.outstanding(),lan.outstanding());
        }
        if (!(running & (1u<<2))) return;
        static bool ccEtherActive = false;
        static bool ccEtherFirstRx = false;
        static bool ccEtherFirstTx = false;
        static ModemRouter::NetworkSettings ccEtherCfg = {};
        static uint64_t ccEtherNextLog = 0;
        static uint64_t ccEtherRetryAt = 0;
        const auto &nas = l.queries[ModemRouter::servingQuery];
        auto stopCcEther = [&]() {
            mpssLog("K80 MPSS cc en1 detach wds=%u susp=%u set=%u home=%u online=%u\n",
                    unsigned(l.wdsStarted), unsigned(l.wdsSuspended),
                    unsigned(l.queries[ModemRouter::settingsQuery].done),
                    unsigned(nas.home), unsigned(l.queries[ModemRouter::modeQuery].online));
            if (ZornPdp::device && ZornPdp::systemData) ZornPdp::stop();
            ccEtherActive = false;
            ccEtherCfg = {};
        };
        const bool etherEligible = l.ipaReady && l.dataSetup && l.ccWdsBound &&
            l.wdsStarted && !l.wdsSuspended &&
            l.queries[ModemRouter::cardQuery].usimReady &&
            l.queries[ModemRouter::modeQuery].online &&
            nas.online && nas.registered && (nas.home || !nas.done) &&
            l.queries[ModemRouter::settingsQuery].done &&
            l.network.address && l.network.gateway;
        if (ccEtherActive && (!etherEligible ||
            l.network.address != ccEtherCfg.address ||
            l.network.gateway != ccEtherCfg.gateway ||
            l.network.mask != ccEtherCfg.mask ||
            l.network.dns != ccEtherCfg.dns ||
            l.network.mtu != ccEtherCfg.mtu)) {
            stopCcEther();
        }
        if (etherEligible && nas.home && !ccEtherActive && mach_absolute_time() >= ccEtherRetryAt) {
            ZornPdp::systemData = true;
            const int rc = ZornPdp::startEther(l.network.address, l.network.gateway,
                                               l.network.mask, l.network.dns, l.network.mtu);
            mpssLog("K80 MPSS cc en1 attach=%d mtu=%u mux=2\n", rc, l.network.mtu);
            if (rc == 0) {
                ccEtherActive = true;
                ccEtherCfg = l.network;
                ccEtherFirstRx = false;
                ccEtherFirstTx = false;
                ccEtherRetryAt = 0;
                clock_interval_to_deadline(10000, kMillisecondScale, &ccEtherNextLog);
            } else {
                if (ZornPdp::device && ZornPdp::systemData) ZornPdp::stop();
                clock_interval_to_deadline(2000, kMillisecondScale, &ccEtherRetryAt);
            }
        }
        auto ccIngress = [](const uint8_t *data,unsigned n) {
            if (!Qmap::ingressAny(data,n,[](uint32_t mux,const uint8_t *ip,unsigned len,uint32_t ver) {
                if (mux == 2u && ver == 4u && ZornPdp::device && ZornPdp::systemData) {
                    if (ModemRouter::link && ModemRouter::link->queries[ModemRouter::servingQuery].home) {
                        ZornPdp::receive(ip, len);
                        if (!ccEtherFirstRx) {
                            ccEtherFirstRx = true;
                            mpssLog("K80 MPSS cc en1 first RX mux=2 bytes=%u\n", len);
                        }
                    }
                    return;
                }
                if (ccReceiver && ModemRouter::link &&
                    ModemRouter::ccDataAllowed(*ModemRouter::link, mach_absolute_time()))
                    ccReceiver(mux,ip,len,ver);
                if (++received == 1) mpssLog("K80 MPSS cc first RX mux=%u bytes=%u v=%u\n",mux,len,ver);
            })) ++malformed;
        };
        if (!downlink.poll(gsi,plan,dma,ccIngress) ||
            !uplink.poll(gsi,plan,dma,ccIngress) ||
            !downlink.replenish(gsi,plan,dma)) return failPackets();
        if (ccEtherActive && nas.home && ZornPdp::device && ZornPdp::systemData) {
            while (uplink.outstanding() < uplink.slots) {
                if (!ZornPdp::transmit([&](const uint8_t *ip, unsigned len) {
                    const bool posted = uplink.post(gsi, plan, dma, ip, len, 2u);
                    if (posted && !ccEtherFirstTx) {
                        ccEtherFirstTx = true;
                        mpssLog("K80 MPSS cc en1 first TX mux=2 bytes=%u\n", len);
                    }
                    return posted;
                })) break;
            }
            if (mach_absolute_time() >= ccEtherNextLog) {
                clock_interval_to_deadline(10000, kMillisecondScale, &ccEtherNextLog);
                mpssLog("K80 MPSS en1 media=%u out=%u queued=%u drop=%u v4=%u flags=%x\n",
                        __atomic_load_n(&ZornPdp::mediaQueries,__ATOMIC_RELAXED),
                        __atomic_load_n(&ZornPdp::outputCalls,__ATOMIC_RELAXED),
                        __atomic_load_n(&ZornPdp::queuedFrames,__ATOMIC_RELAXED),
                        __atomic_load_n(&ZornPdp::txDropped,__ATOMIC_RELAXED),
                        unsigned(ZornPdp::hasIpv4()),
                        unsigned(ifnet_flags(ZornPdp::device)));
                ZornPdp::stats();
                mpssLog("K80 MPSS en1 ipa tx=%u/%u rx=%u ip=%u lan=%u aggr=%x ch1=%x/%x ev3=%x\n",
                        uplink.completed,uplink.posted,downlink.completed,received,lan.completed,
                        rd(config,0x120),gsi.read(0x14000+1*128),gsi.read(0x14010+1*128),gsi.read(0x1c010+3*128));
            }
        }
        return;
    }
#endif
    // Post receive space at mux bind. Keep the interface and IP traffic
    // gated on a current, non-roaming packet attachment and WDS settings.
    if (l.ipaReady && l.dataSetup && !(running & (1u<<2))) {
        if (!startPacketChannel(3) || !downlink.replenish(gsi,plan,dma) ||
            !startPacketChannel(2)) return failPackets();
        mpssLog("K80 MPSS data channels active rx=%u lan=%u\n",downlink.outstanding(),lan.outstanding());
    }
    const auto &nas = l.queries[ModemRouter::servingQuery];
    if (!nas.online || !nas.registered || !l.ipaReady || !l.dataSetup ||
        !l.wdsStarted || !l.queries[ModemRouter::cardQuery].usimReady) {
        if (packetAttempted) failPackets();
        return;
    }
    if (!nas.home) {
        // Freeze both directions during a partial indication. A negative
        // or timed-out snapshot tears the interface down.
        if (packetAttempted && nas.done) failPackets();
        return;
    }
    if (l.wdsSuspended || !l.queries[ModemRouter::settingsQuery].done) return;
    const auto &net=l.network;
    if (!net.address || !net.gateway) return failPackets();
    // Do not forward an old source address after WDS renumbering.
    static ModemRouter::NetworkSettings configured;
    if (packetAttempted && (net.address!=configured.address || net.gateway!=configured.gateway ||
        net.mask!=configured.mask || net.dns!=configured.dns || net.mtu!=configured.mtu)) {
        mpssLog("K80 MPSS WDS lease changed, withdrawing interface\n");
        return failPackets();
    }
    if (!packetAttempted) {
        packetAttempted=true;
        configured=net;
        ZornPdp::systemData=l.owner==ModemRouter::DataOwner::System;
        if (ZornPdp::systemData) {
            const int rc=ZornPdp::startEther(net.address,net.gateway,net.mask,net.dns,net.mtu);
            mpssLog("K80 MPSS en1 attach=%d mtu=%u\n",rc,net.mtu);
            if (rc) return failPackets();
        } else {
            const int rc=ZornPdp::start(net.address,net.gateway,net.mtu);
            mpssLog("K80 MPSS pdp_ip0 attach=%d\n",rc);
            if (rc) return failPackets();
            auto &fetch=ZornPdp::fetch;
            const int check=fetch.begin(l.network.address,l.network.gateway,l.network.dns);
            if (check) fetch.finish();
            mpssLog("K80 MPSS pdp scoped=%u DNS request rc=%d\n",unsigned(!!fetch.gateway),check);
        }
    }
    unsigned status=0,body=0;
    auto &check=ZornPdp::fetch;
    const int error=check.poll(status,body);
    if (error || status) {
        mpssLog("K80 MPSS pdp phase=%u error=%d HTTP=%u bodyBytes=%u\n",
                unsigned(check.phase),error,status,body);
        packetStats();
        check.finish();
    }
    if (ZornPdp::systemData) {
        static uint64_t next;
        if (mach_absolute_time()>=next) {
            clock_interval_to_deadline(10000,kMillisecondScale,&next);
            mpssLog("K80 MPSS en1 media=%u out=%u queued=%u drop=%u v4=%u flags=%x\n",
                    __atomic_load_n(&ZornPdp::mediaQueries,__ATOMIC_RELAXED),
                    __atomic_load_n(&ZornPdp::outputCalls,__ATOMIC_RELAXED),
                    __atomic_load_n(&ZornPdp::queuedFrames,__ATOMIC_RELAXED),
                    __atomic_load_n(&ZornPdp::txDropped,__ATOMIC_RELAXED),
                    unsigned(ZornPdp::hasIpv4()),
                    unsigned(ifnet_flags(ZornPdp::device)));
            ZornPdp::stats();
            mpssLog("K80 MPSS en1 ipa tx=%u/%u rx=%u ip=%u lan=%u aggr=%x ch1=%x/%x ev3=%x\n",
                    uplink.completed,uplink.posted,downlink.completed,received,lan.completed,
                    rd(config,0x120),gsi.read(0x14000+1*128),gsi.read(0x14010+1*128),gsi.read(0x1c010+3*128));
        }
    }
    auto ingress = [](const uint8_t *data,unsigned n) {
        if (!downlink.completed && n>=4)
            mpssLog("K80 MPSS first RX bytes=%u ext=%u control=%u muxMatch=%u\n",n,
                    unsigned(!!(data[0]&64)),unsigned(!!(data[0]&128)),unsigned(data[1]==1));
        if (!Qmap::ingress(data,n,1,[](const uint8_t *ip,unsigned len) {
            ZornPdp::receive(ip,len);
            if (++received==1) mpssLog("K80 MPSS first QMAP IP received\n");
        })) ++malformed;
    };
    const bool firstCompletion=!uplink.completed;
    if (!downlink.poll(gsi,plan,dma,ingress) || !uplink.poll(gsi,plan,dma,ingress) ||
        !downlink.replenish(gsi,plan,dma)) return failPackets();
    if (firstCompletion && uplink.completed) packetStats();
    while (uplink.outstanding()<uplink.slots) {
        if (!ZornPdp::transmit([&](const uint8_t *ip,unsigned len) {
            const bool posted=uplink.post(gsi,plan,dma,ip,len);
            if (posted && uplink.posted==1) mpssLog("K80 MPSS first TX IP bytes=%u\n",len);
            return posted;
        })) break;
    }
}
