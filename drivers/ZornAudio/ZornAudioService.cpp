// SPDX-License-Identifier: BSD-2-Clause-Patent
/*
 * ZornAudio IOService & IOUserClient for Redmi K80 (SM8650-AB).
 * Exposes the shared control page and stereo playback ring to audiomxd/mediaserverd
 * via ZornAudio.driver (CoreAudio AudioServerPlugIn), and adjusts CoreAudio's 24 MHz
 * host clock constant to SM8650's 19.2 MHz timer frequency.
 */
#include <IOKit/IOService.h>
#include <IOKit/IOUserClient.h>
#include <IOKit/IOBufferMemoryDescriptor.h>
#include <IOKit/IOPlatformExpert.h>
#include <IOKit/IOLib.h>
#include <kern/clock.h>
#include "ZornAudioAbi.h"

extern "C" IOBufferMemoryDescriptor *zorn_audio_memory(uint32_t type);
extern "C" int zorn_audio_request(uint32_t selector);
extern "C" vm_offset_t phystokv(uint64_t pa);
extern "C" uint64_t pmap_find_pa(void *pmap, uint64_t va);

// [0] state (1=published, <0=fail), [1] opens, [2] closes, [3] requests,
// [4] refused, [5] maps, [6] host_clock_step, [7] peak_s16
extern "C" volatile int32_t zorn_audio_svc_stats[8] = { 0, 0, 0, 0, 0, 0, -1, 0 };

static IOReturn setHostClock(task_t task, uint64_t address) {
    constexpr uint64_t kApple24MHz = 0x4176e36000000000ULL; // 24000000.0
    zorn_audio_svc_stats[6] = 1;
    if ((address & 7u) || address < 0x180000000ULL || address >= 0x400000000ULL) {
        return kIOReturnBadArgument;
    }
    IOMemoryDescriptor *memory = IOMemoryDescriptor::withAddressRange(address, 8, kIODirectionOut, task);
    if (!memory) return kIOReturnNoMemory;
    zorn_audio_svc_stats[6] = 2;
    IOReturn r = memory->prepare();
    if (r != kIOReturnSuccess) {
        memory->release();
        return r;
    }
    uint64_t seen = 0;
    zorn_audio_svc_stats[6] = 3;
    r = copyin(address, &seen, 8) ? kIOReturnNotReadable : kIOReturnNoResources;
    const uint64_t pa = (r == kIOReturnNoResources) ? pmap_find_pa(get_task_pmap(task), address) : 0;
    if (pa) {
        zorn_audio_svc_stats[6] = 4;
        volatile uint64_t *value = reinterpret_cast<volatile uint64_t *>(phystokv(pa));
        mach_timebase_info_data_t tb;
        clock_timebase_info(&tb);
        const uint64_t hz = 1000000000ULL * tb.denom / tb.numer;
        const unsigned top = 63u - static_cast<unsigned>(__builtin_clzll(hz));
        const uint64_t bits = (static_cast<uint64_t>(1023u + top) << 52) |
                              ((hz << (52u - top)) & ((1ULL << 52) - 1ULL));
        r = kIOReturnUnsupported;
        if (*value == seen && (seen == kApple24MHz || seen == bits)) {
            zorn_audio_svc_stats[6] = 5;
            *value = bits;
            __asm__ volatile("dsb sy" ::: "memory");
            zorn_audio_svc_stats[6] = 0;
            r = kIOReturnSuccess;
        }
    }
    memory->complete();
    memory->release();
    return r;
}

class ZornAudio : public IOService {
    OSDeclareDefaultStructors(ZornAudio)
public:
    bool startAudio() {
        setProperty("NativeSandboxGrantProcess", "audiomxd,mediaserverd");
        setProperty("IOUserClientClass", "ZornAudioUserClient");
        registerService();
        return true;
    }
};
OSDefineMetaClassAndStructors(ZornAudio, IOService)

class ZornAudioUserClient : public IOUserClient {
    OSDeclareDefaultStructors(ZornAudioUserClient)
    task_t owner = nullptr;
public:
    bool initWithTask(task_t task, void *security, UInt32 type, OSDictionary *properties) override {
        if (!IOUserClient::initWithTask(task, security, type, properties)) return false;
        owner = task;
        return true;
    }
    bool start(IOService *provider) override {
        if (!OSDynamicCast(ZornAudio, provider) || !IOUserClient::start(provider)) return false;
        zorn_audio_svc_stats[1] = zorn_audio_svc_stats[1] + 1;
        return true;
    }
    IOReturn clientClose() override {
        (void)zorn_audio_request(ZornAudioStopOutput);
        (void)zorn_audio_request(ZornAudioStopReceiver);
        zorn_audio_svc_stats[2] = zorn_audio_svc_stats[2] + 1;
        terminate();
        return kIOReturnSuccess;
    }
    IOReturn clientMemoryForType(UInt32 type, IOOptionBits *options, IOMemoryDescriptor **memory) override {
        IOBufferMemoryDescriptor *m = zorn_audio_memory(type);
        if (!m) return kIOReturnBadArgument;
        *options = 0;
        *memory = m;
        zorn_audio_svc_stats[5] = zorn_audio_svc_stats[5] + 1;
        return kIOReturnSuccess;
    }
    IOReturn externalMethod(uint32_t selector, IOExternalMethodArguments *args,
                            IOExternalMethodDispatch *dispatch, OSObject *target, void *reference) override {
        (void)dispatch; (void)target; (void)reference;
        if (selector == ZornAudioSetHostClock && args->scalarInputCount == 1 && !args->structureInputSize) {
            return setHostClock(owner, args->scalarInput[0]);
        }
        if (selector > ZornAudioStopReceiver || args->scalarInputCount || args->structureInputSize) {
            return kIOReturnBadArgument;
        }
        zorn_audio_svc_stats[3] = zorn_audio_svc_stats[3] + 1;
        if (zorn_audio_request(selector) != 0) {
            zorn_audio_svc_stats[4] = zorn_audio_svc_stats[4] + 1;
            return kIOReturnNotReady;
        }
        return kIOReturnSuccess;
    }
};
OSDefineMetaClassAndStructors(ZornAudioUserClient, IOUserClient)

extern "C" void zorn_audio_service_start(void) {
    ZornAudio *audio = OSTypeAlloc(ZornAudio);
    if (!audio || !audio->init() || !audio->attach(IOService::getPlatform())) {
        if (audio) audio->release();
        zorn_audio_svc_stats[0] = -1;
        return;
    }
    if (!audio->start(IOService::getPlatform()) || !audio->startAudio()) {
        zorn_audio_svc_stats[0] = -2;
        audio->detach(IOService::getPlatform());
        audio->release();
        return;
    }
    zorn_audio_svc_stats[0] = 1;
    audio->release();
}
