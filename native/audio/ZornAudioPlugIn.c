// SPDX-License-Identifier: BSD-2-Clause-Patent
/*
 * CoreAudio AudioServerPlugIn for Redmi K80 (zorn, SM8650-AB) on iOS 26.
 * Exposes the built-in iPhone HAL devices VirtualAudio expects for native
 * speaker (`pspk`) and earpiece receiver (`prec`) routing:
 * "Speaker", "Receiver", "Hawking", "Actuator", and "Codec".
 * Strictly enforces <= 30% physical speaker ceiling (kMaxGain = 0.30f and
 * +/-ZORN_AUDIO_MAX_SAMPLE_S16) and <= 30% physical earpiece ceiling
 * (kMaxReceiverGain = 0.30f and +/-ZORN_AUDIO_MAX_RECEIVER_S16).
 */
#include <CoreAudio/AudioServerPlugIn.h>
#include <CoreFoundation/CoreFoundation.h>
#include <IOKit/IOKitLib.h>
#include <dlfcn.h>
#if __has_feature(ptrauth_calls)
#include <ptrauth.h>
#endif
#include <mach/mach.h>
#include <mach/mach_time.h>
#include <mach-o/dyld.h>
#include <mach-o/loader.h>
#include <math.h>
#include <os/log.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stddef.h>
#include <string.h>
#include <sys/mman.h>
#include "ZornAudioAbi.h"

#define kPlugIn kAudioObjectPlugInObject
#define kPlugInBundleID "org.unixnu.zorn.audio"
#define kMicSourceCode 'imic'

enum {
    kDevSpeaker = 0,
    kDevReceiver = 1,
    kDevHawking = 2,
    kDevActuator = 3,
    kDevCodec = 4,
    kNumDevs = 5,
};

enum {
    kSubDevice = 0,
    kSubOutStream = 1,
    kSubInStream = 2,
    kSubVolume = 3,
    kSubDataSource = 4,
    kSubMute = 5,
};

typedef struct {
    const char *uid;
    UInt32 outChannels;
    UInt32 inChannels;
    Boolean hasVolume;
    Boolean hasDataSource;
} BuiltInDevDesc;

static const BuiltInDevDesc kBuiltInDevs[kNumDevs] = {
    { "Speaker",  ZORN_AUDIO_OUT_CHANNELS, 2u, true,  false }, /* bit 0 */
    { "Receiver", 1u,                      0u, true,  false }, /* bit 1 */
    { "Hawking",  0u,                      1u, false, false }, /* bit 2 */
    { "Actuator", 1u,                      0u, false, false }, /* bit 3 */
    { "Codec",    0u,                      1u, false, true  }, /* bit 4 */
};

static inline AudioObjectID devObjId(UInt32 idx, UInt32 sub) {
    return (AudioObjectID)(16u + idx * 8u + sub);
}

static inline int decodeObj(AudioObjectID o, UInt32 *outIdx, UInt32 *outSub) {
    if (o < 16u) return 0;
    const UInt32 rel = (UInt32)o - 16u;
    const UInt32 idx = rel / 8u;
    const UInt32 sub = rel % 8u;
    if (idx >= kNumDevs || sub > kSubMute) return 0;
    const BuiltInDevDesc *desc = &kBuiltInDevs[idx];
    if (sub == kSubOutStream && desc->outChannels == 0u) return 0;
    if (sub == kSubInStream && desc->inChannels == 0u) return 0;
    if ((sub == kSubVolume || sub == kSubMute) && !desc->hasVolume) return 0;
    if (sub == kSubDataSource && !desc->hasDataSource) return 0;
    *outIdx = idx;
    *outSub = sub;
    return 1;
}

static const Float64 kRate = ZORN_AUDIO_RATE;
static const UInt32 kZeroPeriod = ZORN_AUDIO_RING_FRAMES;

/* Hard speaker protection ceiling: 30% linear (-10.46 dB) at 100% iOS volume. */
/* Hard earpiece protection ceiling: 30% linear (-10.46 dB) at 100% iOS volume. */
static const Float32 kMinDb = -48.0f;
static const Float32 kMaxGain = 0.30f;
static const Float32 kMaxReceiverGain = 0.30f;

static AudioServerPlugInHostRef gHost;
static pthread_mutex_t gLock = PTHREAD_MUTEX_INITIALIZER;
static atomic_uint gRefs = 1;
static io_connect_t gConnect;
static ZornAudioControl *gControl;
static int16_t *gOut;

static UInt32 gDevRunning[kNumDevs];
static UInt64 gDevAnchor[kNumDevs];
static UInt64 gDevPeriods[kNumDevs];
static UInt32 gOutActive[kNumDevs] = { 1u, 1u, 1u, 1u, 1u };
static UInt32 gInActive[kNumDevs] = { 1u, 1u, 1u, 1u, 1u };
static Float32 gSpeakerVolume = 0.75f;
static Float32 gReceiverVolume = 0.75f;
static UInt32 gDevMuted[kNumDevs];
static UInt32 gExsm[kNumDevs];
static UInt32 gSiso[kNumDevs];
static UInt32 gDrte[kNumDevs];

static Float64 gHostTicksPerFrame;
static uint64_t gSpeakerZeroOrigin;
static uint64_t gSpeakerZeroSeed;

static void setHostClock(void);

static int mapType(uint32_t type, void **out) {
    mach_vm_address_t address = 0;
    mach_vm_size_t size = 0;
    if (IOConnectMapMemory64(gConnect, type, mach_task_self(), &address, &size, kIOMapAnywhere) != kIOReturnSuccess) {
        return -1;
    }
    *out = (void *)(uintptr_t)address;
    return 0;
}

static int connectService(void) {
    if (gControl) return 0;
    io_service_t service = IOServiceGetMatchingService(kIOMainPortDefault, IOServiceMatching(ZORN_AUDIO_CLASS));
    if (!service) return -1;
    kern_return_t kr = IOServiceOpen(service, mach_task_self(), 0, &gConnect);
    IOObjectRelease(service);
    if (kr != KERN_SUCCESS) return -1;

    void *control = NULL, *out = NULL;
    if (mapType(ZornAudioMemoryControl, &control) || mapType(ZornAudioMemoryOutput, &out)) {
        IOServiceClose(gConnect);
        gConnect = 0;
        return -1;
    }
    ZornAudioControl *c = control;
    if (c->magic != ZORN_AUDIO_MAGIC || c->version != ZORN_AUDIO_VERSION) {
        IOServiceClose(gConnect);
        gConnect = 0;
        return -1;
    }
    gOut = out;
    gControl = c;
    gHostTicksPerFrame = (Float64)c->ticks_per_frame_q32 / 4294967296.0;
    setHostClock();
    return 0;
}

static kern_return_t callService(uint32_t selector) {
    return gConnect ? IOConnectCallScalarMethod(gConnect, selector, NULL, 0, NULL, NULL) : KERN_FAILURE;
}

static void setHostClock(void) {
    if (!gControl) return;
    ZornAudioDiag *diag = (ZornAudioDiag *)((uint8_t *)gControl + ZORN_AUDIO_DIAG_OFFSET);
    void *const signed_symbol = dlsym(RTLD_DEFAULT, "AudioGetHostClockFrequency");
#if __has_feature(ptrauth_calls)
    const uintptr_t symbol = (uintptr_t)ptrauth_strip(signed_symbol, ptrauth_key_function_pointer);
    Float64 (*frequency)(void) = (Float64 (*)(void))signed_symbol;
#else
    const uintptr_t symbol = (uintptr_t)signed_symbol & (((uintptr_t)1 << 47) - 1);
    Float64 (*frequency)(void) = (Float64 (*)(void))symbol;
#endif
    if (!symbol) {
        diag->host_clock_result = -1;
        return;
    }
    const uint32_t *code = (const uint32_t *)symbol;
    const uint32_t adrp = code[0], ldr = code[1];
    if ((adrp & 0x9f000000u) != 0x90000000u || (ldr & 0xffc00000u) != 0xfd400000u || ((ldr >> 5) & 31u) != (adrp & 31u)) {
        diag->host_clock_result = -1;
        return;
    }
    int64_t page = (int64_t)((((adrp >> 5) & 0x7ffffu) << 2) | ((adrp >> 29) & 3u));
    if (page & (1 << 20)) page -= 1 << 21;
    const uint64_t address = ((uintptr_t)code & ~(uintptr_t)0xfff) + (uint64_t)(page << 12) + ((ldr >> 10) & 0xfffu) * 8u;
    const kern_return_t r = IOConnectCallScalarMethod(gConnect, ZornAudioSetHostClock, &address, 1, NULL, NULL);
    diag->host_clock_result = r;
    diag->host_clock = (uint32_t)frequency();
}

static AudioStreamBasicDescription streamFormat(UInt32 channels) {
    AudioStreamBasicDescription f = {0};
    f.mSampleRate = kRate;
    f.mFormatID = kAudioFormatLinearPCM;
    f.mFormatFlags = kAudioFormatFlagIsFloat | kAudioFormatFlagsNativeEndian | kAudioFormatFlagIsPacked;
    f.mBytesPerPacket = 4u * channels;
    f.mFramesPerPacket = 1u;
    f.mBytesPerFrame = 4u * channels;
    f.mChannelsPerFrame = channels;
    f.mBitsPerChannel = 32u;
    return f;
}

#define REPLY(type, value) do { \
    if (inDataSize < sizeof(type)) return kAudioHardwareBadPropertySizeError; \
    *(type *)outData = (value); \
    *outDataSize = sizeof(type); \
    return 0; \
} while (0)

#define REPLY_CSTR(text) do { \
    if (inDataSize < sizeof(CFStringRef)) return kAudioHardwareBadPropertySizeError; \
    *(CFStringRef *)outData = CFStringCreateWithCString(NULL, (text), kCFStringEncodingUTF8); \
    *outDataSize = sizeof(CFStringRef); \
    return 0; \
} while (0)

static UInt32 latencyFrames(UInt32 idx) {
    if (idx != kDevSpeaker && idx != kDevReceiver) return 0u;
    return gControl ? gControl->lead_frames : 2u * ZORN_AUDIO_PERIOD_FRAMES;
}

static Float32 toDb(Float32 scalar) {
    if (scalar < 0.0f) scalar = 0.0f;
    if (scalar > 1.0f) scalar = 1.0f;
    return kMinDb * (1.0f - scalar);
}

static Float32 toScalar(Float32 db) {
    Float32 scalar = 1.0f + db / (-kMinDb);
    if (scalar < 0.0f) scalar = 0.0f;
    if (scalar > 1.0f) scalar = 1.0f;
    return scalar;
}

static Float32 effectiveSpeakerGain(void) {
    if (gDevMuted[kDevSpeaker] || gSpeakerVolume <= 0.0f) return 0.0f;
    return powf(10.0f, toDb(gSpeakerVolume) / 20.0f) * kMaxGain;
}

static Float32 effectiveReceiverGain(void) {
    if (gDevMuted[kDevReceiver] || gReceiverVolume <= 0.0f) return 0.0f;
    return powf(10.0f, toDb(gReceiverVolume) / 20.0f) * kMaxReceiverGain;
}

static void keepImageResident(void) {
    Dl_info info;
    if (!dladdr((const void *)&keepImageResident, &info) || !info.dli_fbase) return;
    const struct mach_header_64 *header = info.dli_fbase;
    if (header->magic != MH_MAGIC_64) return;
    intptr_t slide = 0;
    const struct load_command *cmd = (const struct load_command *)(header + 1);
    const struct load_command *first = cmd;
    for (uint32_t i = 0; i < header->ncmds; ++i, cmd = (const struct load_command *)((const uint8_t *)cmd + cmd->cmdsize)) {
        const struct segment_command_64 *seg = (const struct segment_command_64 *)cmd;
        if (cmd->cmd == LC_SEGMENT_64 && !strcmp(seg->segname, "__TEXT")) {
            slide = (intptr_t)header - (intptr_t)seg->vmaddr;
        }
    }
    cmd = first;
    for (uint32_t i = 0; i < header->ncmds; ++i, cmd = (const struct load_command *)((const uint8_t *)cmd + cmd->cmdsize)) {
        const struct segment_command_64 *seg = (const struct segment_command_64 *)cmd;
        if (cmd->cmd != LC_SEGMENT_64 || !seg->vmsize || !strcmp(seg->segname, "__LINKEDIT")) continue;
        (void)mlock((const void *)(uintptr_t)(seg->vmaddr + (uint64_t)slide), (size_t)seg->vmsize);
    }
}

static HRESULT QueryInterface(void *self, REFIID uuid, LPVOID *out);
static ULONG AddRef(void *self) { (void)self; return atomic_fetch_add(&gRefs, 1) + 1; }
static ULONG Release(void *self) { (void)self; UInt32 r = atomic_fetch_sub(&gRefs, 1); return r ? r - 1 : 0; }

static OSStatus Initialize(AudioServerPlugInDriverRef d, AudioServerPlugInHostRef host) {
    (void)d;
    gHost = host;
    keepImageResident();
    pthread_mutex_lock(&gLock);
    (void)connectService();
    if (gControl) {
        ZornAudioDiag *diag = (ZornAudioDiag *)((uint8_t *)gControl + ZORN_AUDIO_DIAG_OFFSET);
        diag->loads += 1;
        diag->volume_milli = (UInt32)(gSpeakerVolume * 1000.0f);
    }
    pthread_mutex_unlock(&gLock);
    os_log(OS_LOG_DEFAULT, "ZornAudioPlugIn: initialized built-in devices (Speaker/Receiver/Hawking/Actuator/Codec)");
    return 0;
}

static OSStatus CreateDevice(AudioServerPlugInDriverRef d, CFDictionaryRef desc, const AudioServerPlugInClientInfo *c, AudioObjectID *o) {
    (void)d; (void)desc; (void)c; (void)o; return kAudioHardwareUnsupportedOperationError;
}
static OSStatus DestroyDevice(AudioServerPlugInDriverRef d, AudioObjectID o) {
    (void)d; (void)o; return kAudioHardwareUnsupportedOperationError;
}
static OSStatus AddDeviceClient(AudioServerPlugInDriverRef d, AudioObjectID o, const AudioServerPlugInClientInfo *c) {
    (void)d; (void)o; (void)c; return 0;
}
static OSStatus RemoveDeviceClient(AudioServerPlugInDriverRef d, AudioObjectID o, const AudioServerPlugInClientInfo *c) {
    (void)d; (void)o; (void)c; return 0;
}
static OSStatus PerformDeviceConfigurationChange(AudioServerPlugInDriverRef d, AudioObjectID o, UInt64 a, void *info) {
    (void)d; (void)o; (void)a; (void)info; return 0;
}
static OSStatus AbortDeviceConfigurationChange(AudioServerPlugInDriverRef d, AudioObjectID o, UInt64 a, void *info) {
    (void)d; (void)o; (void)a; (void)info; return 0;
}

static Boolean HasProperty(AudioServerPlugInDriverRef d, AudioObjectID o, pid_t pid, const AudioObjectPropertyAddress *a);
static OSStatus GetPropertyDataSize(AudioServerPlugInDriverRef d, AudioObjectID o, pid_t pid, const AudioObjectPropertyAddress *a,
                                    UInt32 qs, const void *q, UInt32 *size);
static OSStatus GetPropertyData(AudioServerPlugInDriverRef d, AudioObjectID o, pid_t pid, const AudioObjectPropertyAddress *a,
                                UInt32 qs, const void *q, UInt32 inDataSize, UInt32 *outDataSize, void *outData);

static OSStatus IsPropertySettable(AudioServerPlugInDriverRef d, AudioObjectID o, pid_t pid, const AudioObjectPropertyAddress *a, Boolean *out) {
    UInt32 idx = 0, sub = 0;
    const int valid = decodeObj(o, &idx, &sub);
    if (gControl && valid) {
        ZornAudioDiag *diag = (ZornAudioDiag *)((uint8_t *)gControl + ZORN_AUDIO_DIAG_OFFSET);
        diag->gaps += 1;
        diag->where[2] |= (1u << idx);
    }
    *out = valid && (
        (sub == kSubVolume && (a->mSelector == kAudioLevelControlPropertyScalarValue || a->mSelector == kAudioLevelControlPropertyDecibelValue)) ||
        (sub == kSubMute && a->mSelector == kAudioBooleanControlPropertyValue) ||
        (sub == kSubDataSource && a->mSelector == kAudioSelectorControlPropertyCurrentItem) ||
        ((sub == kSubOutStream || sub == kSubInStream) && (a->mSelector == kAudioStreamPropertyVirtualFormat || a->mSelector == kAudioStreamPropertyPhysicalFormat || a->mSelector == kAudioStreamPropertyIsActive)) ||
        (sub == kSubDevice && (a->mSelector == kAudioDevicePropertyNominalSampleRate || a->mSelector == 'exsm' || a->mSelector == 'siso' || a->mSelector == 'drte'))
    );
    return HasProperty(d, o, pid, a) ? 0 : kAudioHardwareUnknownPropertyError;
}

static OSStatus SetPropertyData(AudioServerPlugInDriverRef d, AudioObjectID o, pid_t pid, const AudioObjectPropertyAddress *a,
                                UInt32 qs, const void *q, UInt32 size, const void *data) {
    (void)d; (void)pid; (void)qs; (void)q;
    OSStatus res = kAudioHardwareUnknownPropertyError;
    UInt32 idx = 0, sub = 0;
    if (!decodeObj(o, &idx, &sub)) goto done;
    if (gControl) {
        ZornAudioDiag *diag = (ZornAudioDiag *)((uint8_t *)gControl + ZORN_AUDIO_DIAG_OFFSET);
        diag->selector[1] |= (1u << idx);
    }
    if (sub == kSubVolume && size >= sizeof(Float32)) {
        Float32 v = *(const Float32 *)data;
        if (a->mSelector == kAudioLevelControlPropertyDecibelValue) v = toScalar(v);
        else if (a->mSelector != kAudioLevelControlPropertyScalarValue) goto done;
        v = v < 0.0f ? 0.0f : v > 1.0f ? 1.0f : v;
        if (idx == kDevReceiver) gReceiverVolume = v;
        else gSpeakerVolume = v;
        if (gControl && idx == kDevSpeaker) {
            ZornAudioDiag *diag = (ZornAudioDiag *)((uint8_t *)gControl + ZORN_AUDIO_DIAG_OFFSET);
            diag->volume_milli = (UInt32)(gSpeakerVolume * 1000.0f);
            diag->volume_sets += 1;
            diag->selector[2] |= (1u << idx);
        }
        AudioObjectPropertyAddress changed[2] = {
            { kAudioLevelControlPropertyScalarValue, kAudioObjectPropertyScopeGlobal, kAudioObjectPropertyElementMain },
            { kAudioLevelControlPropertyDecibelValue, kAudioObjectPropertyScopeGlobal, kAudioObjectPropertyElementMain },
        };
        if (gHost) gHost->PropertiesChanged(gHost, o, 2, changed);
        res = 0;
        goto done;
    }
    if (sub == kSubMute && a->mSelector == kAudioBooleanControlPropertyValue) {
        if (size < sizeof(UInt32) || !data) { res = kAudioHardwareBadPropertySizeError; goto done; }
        gDevMuted[idx] = (*(const UInt32 *)data) ? 1u : 0u;
        AudioObjectPropertyAddress changed = { kAudioBooleanControlPropertyValue, kAudioObjectPropertyScopeGlobal, kAudioObjectPropertyElementMain };
        if (gHost) gHost->PropertiesChanged(gHost, o, 1, &changed);
        res = 0;
        goto done;
    }
    if (sub == kSubDataSource && a->mSelector == kAudioSelectorControlPropertyCurrentItem) {
        if (size < sizeof(UInt32)) { res = kAudioHardwareBadPropertySizeError; goto done; }
        res = (*(const UInt32 *)data == kMicSourceCode) ? 0 : kAudioHardwareIllegalOperationError;
        goto done;
    }
    if ((sub == kSubOutStream || sub == kSubInStream) && (a->mSelector == kAudioStreamPropertyVirtualFormat || a->mSelector == kAudioStreamPropertyPhysicalFormat)) {
        const AudioStreamBasicDescription *f = data;
        const UInt32 ch = (sub == kSubOutStream) ? kBuiltInDevs[idx].outChannels : kBuiltInDevs[idx].inChannels;
        res = (size >= sizeof(*f) && f->mSampleRate == kRate && f->mChannelsPerFrame == ch)
            ? 0 : kAudioDeviceUnsupportedFormatError;
        goto done;
    }
    if ((sub == kSubOutStream || sub == kSubInStream) && a->mSelector == kAudioStreamPropertyIsActive) {
        if (size < sizeof(UInt32)) { res = kAudioHardwareBadPropertySizeError; goto done; }
        const UInt32 active = (*(const UInt32 *)data) ? 1u : 0u;
        if (sub == kSubOutStream) gOutActive[idx] = active;
        else gInActive[idx] = active;
        res = 0;
        goto done;
    }
    if (sub == kSubDevice && a->mSelector == kAudioDevicePropertyNominalSampleRate) {
        res = (size >= sizeof(Float64) && *(const Float64 *)data == kRate) ? 0 : kAudioDeviceUnsupportedFormatError;
        goto done;
    }
    if (sub == kSubDevice && (a->mSelector == 'exsm' || a->mSelector == 'siso' || a->mSelector == 'drte')) {
        if (size < sizeof(UInt32)) { res = kAudioHardwareBadPropertySizeError; goto done; }
        const UInt32 v = *(const UInt32 *)data;
        if (a->mSelector == 'exsm') gExsm[idx] = v;
        else if (a->mSelector == 'siso') gSiso[idx] = v;
        else gDrte[idx] = v;
        AudioObjectPropertyAddress changed = { a->mSelector, kAudioObjectPropertyScopeGlobal, kAudioObjectPropertyElementMain };
        if (gHost) gHost->PropertiesChanged(gHost, o, 1, &changed);
        res = 0;
        goto done;
    }
done:
    if (gControl) {
        ZornAudioDiag *diag = (ZornAudioDiag *)((uint8_t *)gControl + ZORN_AUDIO_DIAG_OFFSET);
        diag->gap_frames += 1;
        diag->interval[0] = (UInt32)o;
        diag->interval[1] = a->mSelector;
        diag->interval[2] = (UInt32)res;
        diag->interval[3] = (size >= sizeof(UInt32) && data) ? *(const UInt32 *)data : size;
    }
    return res;
}

static Boolean HasProperty(AudioServerPlugInDriverRef d, AudioObjectID o, pid_t pid, const AudioObjectPropertyAddress *a) {
    UInt32 size = 0;
    return GetPropertyDataSize(d, o, pid, a, 0, NULL, &size) == 0;
}

static UInt32 deviceStreams(UInt32 idx, AudioObjectPropertyScope scope, AudioObjectID *list) {
    UInt32 n = 0;
    const BuiltInDevDesc *desc = &kBuiltInDevs[idx];
    if (scope != kAudioObjectPropertyScopeInput && desc->outChannels) list[n++] = devObjId(idx, kSubOutStream);
    if (scope != kAudioObjectPropertyScopeOutput && desc->inChannels) list[n++] = devObjId(idx, kSubInStream);
    return n;
}

static UInt32 deviceControls(UInt32 idx, AudioObjectPropertyScope scope, AudioObjectID *list) {
    UInt32 n = 0;
    const BuiltInDevDesc *desc = &kBuiltInDevs[idx];
    if (desc->hasVolume && scope != kAudioObjectPropertyScopeInput) {
        list[n++] = devObjId(idx, kSubVolume);
        list[n++] = devObjId(idx, kSubMute);
    }
    if (desc->hasDataSource && scope != kAudioObjectPropertyScopeOutput) list[n++] = devObjId(idx, kSubDataSource);
    return n;
}

static UInt32 deviceOwnedObjects(UInt32 idx, AudioObjectPropertyScope scope, AudioObjectID *list) {
    UInt32 n = deviceStreams(idx, scope, list);
    n += deviceControls(idx, scope, list + n);
    return n;
}

static OSStatus propertyData(AudioObjectID o, const AudioObjectPropertyAddress *a,
                             UInt32 qs, const void *q, UInt32 inDataSize, UInt32 *outDataSize, void *outData, int sizingOnly) {
    const AudioObjectPropertySelector s = a->mSelector;
    if (o == kPlugIn) {
        if (s == kAudioObjectPropertyCustomPropertyInfoList ||
            s == kAudioPlugInPropertyBoxList ||
            s == kAudioPlugInPropertyClockDeviceList) {
            *outDataSize = 0;
            return 0;
        }
        switch (s) {
        case kAudioObjectPropertyBaseClass: REPLY(AudioClassID, kAudioObjectClassID);
        case kAudioObjectPropertyClass: REPLY(AudioClassID, kAudioPlugInClassID);
        case kAudioObjectPropertyOwner: REPLY(AudioObjectID, kAudioObjectUnknown);
        case kAudioObjectPropertyManufacturer:
            if (sizingOnly) { *outDataSize = sizeof(CFStringRef); return 0; }
            REPLY_CSTR("UniXNU");
        case kAudioObjectPropertyOwnedObjects:
        case kAudioPlugInPropertyDeviceList: {
            UInt32 count = inDataSize / (UInt32)sizeof(AudioObjectID);
            if (count > kNumDevs) count = kNumDevs;
            if (!sizingOnly) {
                for (UInt32 i = 0; i < count; ++i) ((AudioObjectID *)outData)[i] = devObjId(i, kSubDevice);
            }
            *outDataSize = (sizingOnly ? kNumDevs : count) * (UInt32)sizeof(AudioObjectID);
            return 0;
        }
        case kAudioPlugInPropertyTranslateUIDToBox:
            REPLY(AudioObjectID, kAudioObjectUnknown);
        case kAudioPlugInPropertyTranslateUIDToDevice: {
            AudioObjectID found = kAudioObjectUnknown;
            if (!sizingOnly && qs >= sizeof(CFStringRef) && q && *(const CFStringRef *)q) {
                CFStringRef uid = *(const CFStringRef *)q;
                for (UInt32 i = 0; i < kNumDevs; ++i) {
                    CFStringRef target = CFStringCreateWithCString(NULL, kBuiltInDevs[i].uid, kCFStringEncodingUTF8);
                    if (target && CFStringCompare(uid, target, 0) == kCFCompareEqualTo) found = devObjId(i, kSubDevice);
                    if (target) CFRelease(target);
                    if (found != kAudioObjectUnknown) break;
                }
            }
            REPLY(AudioObjectID, found);
        }
        case kAudioPlugInPropertyResourceBundle:
            if (sizingOnly) { *outDataSize = sizeof(CFStringRef); return 0; }
            REPLY_CSTR("");
        default:
            return kAudioHardwareUnknownPropertyError;
        }
    }

    UInt32 idx = 0, sub = 0;
    if (!decodeObj(o, &idx, &sub)) return kAudioHardwareBadObjectError;
    const BuiltInDevDesc *desc = &kBuiltInDevs[idx];

    if (s == kAudioObjectPropertyCustomPropertyInfoList ||
        (s == 'taps' && (sub == kSubOutStream || sub == kSubInStream))) {
        *outDataSize = 0;
        return 0;
    }

    switch (sub) {
    case kSubDevice:
        switch (s) {
        case kAudioObjectPropertyBaseClass: REPLY(AudioClassID, kAudioObjectClassID);
        case kAudioObjectPropertyClass: REPLY(AudioClassID, kAudioDeviceClassID);
        case kAudioObjectPropertyOwner: REPLY(AudioObjectID, kPlugIn);
        case kAudioObjectPropertyName:
        case kAudioDevicePropertyDeviceUID:
        case kAudioDevicePropertyModelUID:
        case kAudioObjectPropertyModelName:
            if (sizingOnly) { *outDataSize = sizeof(CFStringRef); return 0; }
            REPLY_CSTR(desc->uid);
        case kAudioObjectPropertyManufacturer:
            if (sizingOnly) { *outDataSize = sizeof(CFStringRef); return 0; }
            REPLY_CSTR("UniXNU");
        case kAudioObjectPropertySerialNumber:
            if (sizingOnly) { *outDataSize = sizeof(CFStringRef); return 0; }
            REPLY_CSTR("0001");
        case kAudioObjectPropertyFirmwareVersion:
            if (sizingOnly) { *outDataSize = sizeof(CFStringRef); return 0; }
            REPLY_CSTR("1.0");
        case kAudioObjectPropertyElementName:
            if (sizingOnly) { *outDataSize = sizeof(CFStringRef); return 0; }
            REPLY_CSTR("");
        case kAudioDevicePropertyConfigurationApplication:
            if (sizingOnly) { *outDataSize = sizeof(CFStringRef); return 0; }
            REPLY_CSTR("com.apple.Preferences");
        case kAudioObjectPropertyIdentify: REPLY(UInt32, 0);
        case 'accs': REPLY(UInt32, 0);
        case 'auto': REPLY(UInt32, 0);
        case 'siso': REPLY(UInt32, gSiso[idx]);
        case 'exsm': REPLY(UInt32, gExsm[idx]);
        case 'drte': REPLY(UInt32, gDrte[idx]);
        case kAudioDevicePropertyTransportType: REPLY(UInt32, kAudioDeviceTransportTypeBuiltIn);
        case kAudioDevicePropertyRelatedDevices: REPLY(AudioObjectID, devObjId(idx, kSubDevice));
        case kAudioDevicePropertyClockDomain: REPLY(UInt32, 0);
        case kAudioDevicePropertyDeviceIsAlive: REPLY(UInt32, 1);
        case kAudioDevicePropertyDeviceIsRunning: REPLY(UInt32, gDevRunning[idx] ? 1u : 0u);
        case kAudioDevicePropertyDeviceCanBeDefaultDevice:
        case kAudioDevicePropertyDeviceCanBeDefaultSystemDevice:
            REPLY(UInt32, desc->outChannels ? 1u : 0u);
        case kAudioDevicePropertyLatency: REPLY(UInt32, 0);
        case kAudioDevicePropertySafetyOffset: REPLY(UInt32, latencyFrames(idx));
        case kAudioDevicePropertyZeroTimeStampPeriod: REPLY(UInt32, kZeroPeriod);
        case kAudioDevicePropertyNominalSampleRate: REPLY(Float64, kRate);
        case kAudioDevicePropertyAvailableNominalSampleRates: {
            const AudioValueRange r = { kRate, kRate };
            REPLY(AudioValueRange, r);
        }
        case kAudioDevicePropertyIsHidden: REPLY(UInt32, 0);
        case kAudioDevicePropertyClockAlgorithm: REPLY(UInt32, kAudioDeviceClockAlgorithmRaw);
        case kAudioDevicePropertyClockIsStable: REPLY(UInt32, 1);
        case kAudioDevicePropertyPreferredChannelsForStereo: {
            if (inDataSize < 2u * sizeof(UInt32)) return kAudioHardwareBadPropertySizeError;
            if (!sizingOnly) {
                ((UInt32 *)outData)[0] = 1u;
                ((UInt32 *)outData)[1] = (desc->outChannels >= 2u) ? 2u : 1u;
            }
            *outDataSize = 2u * (UInt32)sizeof(UInt32);
            return 0;
        }
        case kAudioDevicePropertyPreferredChannelLayout: {
            const UInt32 channels = (a->mScope == kAudioObjectPropertyScopeInput) ? desc->inChannels : desc->outChannels;
            if (channels == 0u) return kAudioHardwareUnknownPropertyError;
            const UInt32 bytes = (UInt32)(offsetof(AudioChannelLayout, mChannelDescriptions) + channels * sizeof(AudioChannelDescription));
            if (sizingOnly) {
                *outDataSize = bytes;
                return 0;
            }
            if (inDataSize < bytes) return kAudioHardwareBadPropertySizeError;
            AudioChannelLayout *l = (AudioChannelLayout *)outData;
            memset(l, 0, bytes);
            l->mChannelLayoutTag = kAudioChannelLayoutTag_UseChannelDescriptions;
            l->mNumberChannelDescriptions = channels;
            l->mChannelDescriptions[0].mChannelLabel = (channels == 1u) ? kAudioChannelLabel_Mono : kAudioChannelLabel_Left;
            if (channels >= 2u) l->mChannelDescriptions[1].mChannelLabel = kAudioChannelLabel_Right;
            *outDataSize = bytes;
            return 0;
        }
        case kAudioDevicePropertyStreams: {
            AudioObjectID list[4];
            UInt32 total = deviceStreams(idx, a->mScope, list);
            if (sizingOnly) {
                *outDataSize = total * (UInt32)sizeof(AudioObjectID);
                return 0;
            }
            UInt32 count = inDataSize / (UInt32)sizeof(AudioObjectID);
            if (count > total) count = total;
            for (UInt32 i = 0; i < count; ++i) ((AudioObjectID *)outData)[i] = list[i];
            *outDataSize = count * (UInt32)sizeof(AudioObjectID);
            return 0;
        }
        case kAudioObjectPropertyControlList: {
            AudioObjectID list[4];
            UInt32 total = deviceControls(idx, a->mScope, list);
            if (sizingOnly) {
                *outDataSize = total * (UInt32)sizeof(AudioObjectID);
                return 0;
            }
            UInt32 count = inDataSize / (UInt32)sizeof(AudioObjectID);
            if (count > total) count = total;
            for (UInt32 i = 0; i < count; ++i) ((AudioObjectID *)outData)[i] = list[i];
            *outDataSize = count * (UInt32)sizeof(AudioObjectID);
            return 0;
        }
        case kAudioObjectPropertyOwnedObjects: {
            AudioObjectID list[6];
            UInt32 total = deviceOwnedObjects(idx, a->mScope, list);
            if (sizingOnly) {
                *outDataSize = total * (UInt32)sizeof(AudioObjectID);
                return 0;
            }
            UInt32 count = inDataSize / (UInt32)sizeof(AudioObjectID);
            if (count > total) count = total;
            for (UInt32 i = 0; i < count; ++i) ((AudioObjectID *)outData)[i] = list[i];
            *outDataSize = count * (UInt32)sizeof(AudioObjectID);
            return 0;
        }
        default:
            return kAudioHardwareUnknownPropertyError;
        }

    case kSubOutStream:
    case kSubInStream: {
        const UInt32 isIn = (sub == kSubInStream) ? 1u : 0u;
        const UInt32 ch = isIn ? desc->inChannels : desc->outChannels;
        switch (s) {
        case kAudioObjectPropertyBaseClass: REPLY(AudioClassID, kAudioObjectClassID);
        case kAudioObjectPropertyClass: REPLY(AudioClassID, kAudioStreamClassID);
        case kAudioObjectPropertyOwner: REPLY(AudioObjectID, devObjId(idx, kSubDevice));
        case kAudioObjectPropertyOwnedObjects: *outDataSize = 0; return 0;
        case kAudioStreamPropertyIsActive: REPLY(UInt32, isIn ? gInActive[idx] : gOutActive[idx]);
        case kAudioStreamPropertyDirection: REPLY(UInt32, isIn);
        case kAudioStreamPropertyTerminalType:
            REPLY(UInt32, isIn ? kAudioStreamTerminalTypeMicrophone
                               : (idx == kDevReceiver ? kAudioStreamTerminalTypeReceiverSpeaker : kAudioStreamTerminalTypeSpeaker));
        case kAudioStreamPropertyStartingChannel: REPLY(UInt32, 1u);
        case kAudioStreamPropertyLatency: REPLY(UInt32, 0u);
        case kAudioStreamPropertyVirtualFormat:
        case kAudioStreamPropertyPhysicalFormat:
            REPLY(AudioStreamBasicDescription, streamFormat(ch));
        case kAudioStreamPropertyAvailableVirtualFormats:
        case kAudioStreamPropertyAvailablePhysicalFormats: {
            const AudioStreamRangedDescription r = { streamFormat(ch), { kRate, kRate } };
            REPLY(AudioStreamRangedDescription, r);
        }
        default:
            return kAudioHardwareUnknownPropertyError;
        }
    }

    case kSubVolume:
        switch (s) {
        case kAudioObjectPropertyBaseClass: REPLY(AudioClassID, kAudioLevelControlClassID);
        case kAudioObjectPropertyClass: REPLY(AudioClassID, kAudioVolumeControlClassID);
        case kAudioObjectPropertyOwner: REPLY(AudioObjectID, devObjId(idx, kSubDevice));
        case kAudioObjectPropertyOwnedObjects: *outDataSize = 0; return 0;
        case kAudioControlPropertyScope: REPLY(AudioObjectPropertyScope, kAudioObjectPropertyScopeOutput);
        case kAudioControlPropertyElement: REPLY(AudioObjectPropertyElement, kAudioObjectPropertyElementMain);
        case kAudioLevelControlPropertyScalarValue:
            REPLY(Float32, idx == kDevReceiver ? gReceiverVolume : gSpeakerVolume);
        case kAudioLevelControlPropertyDecibelValue:
            REPLY(Float32, toDb(idx == kDevReceiver ? gReceiverVolume : gSpeakerVolume));
        case kAudioLevelControlPropertyDecibelRange: {
            const AudioValueRange r = { kMinDb, 0.0 };
            REPLY(AudioValueRange, r);
        }
        case kAudioLevelControlPropertyConvertScalarToDecibels: {
            if (inDataSize < sizeof(Float32)) return kAudioHardwareBadPropertySizeError;
            if (!sizingOnly) *(Float32 *)outData = toDb(*(const Float32 *)outData);
            *outDataSize = sizeof(Float32);
            return 0;
        }
        case kAudioLevelControlPropertyConvertDecibelsToScalar: {
            if (inDataSize < sizeof(Float32)) return kAudioHardwareBadPropertySizeError;
            if (!sizingOnly) *(Float32 *)outData = toScalar(*(const Float32 *)outData);
            *outDataSize = sizeof(Float32);
            return 0;
        }
        default:
            return kAudioHardwareUnknownPropertyError;
        }

    case kSubDataSource:
        switch (s) {
        case kAudioObjectPropertyBaseClass: REPLY(AudioClassID, kAudioSelectorControlClassID);
        case kAudioObjectPropertyClass: REPLY(AudioClassID, kAudioDataSourceControlClassID);
        case kAudioObjectPropertyOwner: REPLY(AudioObjectID, devObjId(idx, kSubDevice));
        case kAudioObjectPropertyOwnedObjects: *outDataSize = 0; return 0;
        case kAudioControlPropertyScope: REPLY(AudioObjectPropertyScope, kAudioObjectPropertyScopeInput);
        case kAudioControlPropertyElement: REPLY(AudioObjectPropertyElement, kAudioObjectPropertyElementMain);
        case kAudioSelectorControlPropertyCurrentItem:
        case kAudioSelectorControlPropertyAvailableItems:
            REPLY(UInt32, kMicSourceCode);
        case kAudioSelectorControlPropertyItemName: {
            if (sizingOnly) { *outDataSize = sizeof(CFStringRef); return 0; }
            if (qs >= sizeof(UInt32) && q && *(const UInt32 *)q == kMicSourceCode) {
                REPLY_CSTR("Bottom");
            }
            REPLY_CSTR("");
        }
        default:
            return kAudioHardwareUnknownPropertyError;
        }

    case kSubMute:
        switch (s) {
        case kAudioObjectPropertyBaseClass: REPLY(AudioClassID, kAudioBooleanControlClassID);
        case kAudioObjectPropertyClass: REPLY(AudioClassID, kAudioMuteControlClassID);
        case kAudioObjectPropertyOwner: REPLY(AudioObjectID, devObjId(idx, kSubDevice));
        case kAudioObjectPropertyOwnedObjects: *outDataSize = 0; return 0;
        case kAudioControlPropertyScope: REPLY(AudioObjectPropertyScope, kAudioObjectPropertyScopeOutput);
        case kAudioControlPropertyElement: REPLY(AudioObjectPropertyElement, kAudioObjectPropertyElementMain);
        case kAudioBooleanControlPropertyValue: REPLY(UInt32, gDevMuted[idx] ? 1u : 0u);
        default:
            return kAudioHardwareUnknownPropertyError;
        }

    default:
        return kAudioHardwareBadObjectError;
    }
}

static OSStatus GetPropertyDataSize(AudioServerPlugInDriverRef d, AudioObjectID o, pid_t pid, const AudioObjectPropertyAddress *a,
                                    UInt32 qs, const void *q, UInt32 *size) {
    (void)d; (void)pid;
    UInt8 scratch[256] = {0};
    UInt32 written = 0;
    const OSStatus r = propertyData(o, a, qs, q, sizeof(scratch), &written, scratch, 1);
    if (r == 0) *size = written;
    return r;
}

static OSStatus GetPropertyData(AudioServerPlugInDriverRef d, AudioObjectID o, pid_t pid, const AudioObjectPropertyAddress *a,
                                UInt32 qs, const void *q, UInt32 inDataSize, UInt32 *outDataSize, void *outData) {
    (void)d; (void)pid;
    UInt32 idx = 0, sub = 0;
    const int valid = decodeObj(o, &idx, &sub);
    if (gControl && valid) {
        ZornAudioDiag *diag = (ZornAudioDiag *)((uint8_t *)gControl + ZORN_AUDIO_DIAG_OFFSET);
        if (sub == kSubDevice) diag->overlaps |= (1u << idx);
        else if (sub == kSubOutStream || sub == kSubInStream) diag->where[0] |= (1u << idx);
        else if (sub == kSubVolume || sub == kSubDataSource) diag->selector[0] |= (1u << idx);
    }
    const OSStatus r = propertyData(o, a, qs, q, inDataSize, outDataSize, outData, 0);
    if (gControl && r == kAudioHardwareUnknownPropertyError) {
        ZornAudioDiag *diag = (ZornAudioDiag *)((uint8_t *)gControl + ZORN_AUDIO_DIAG_OFFSET);
        diag->count += 1;
        diag->selector[3] = a->mSelector;
        diag->where[3] = (valid ? (((idx + 1u) << 24) | (sub << 16)) : 0u) | (a->mScope >> 24);
    }
    return r;
}

static OSStatus StartIO(AudioServerPlugInDriverRef d, AudioObjectID o, UInt32 client) {
    (void)d; (void)client;
    UInt32 idx = 0, sub = 0;
    if (!decodeObj(o, &idx, &sub) || sub != kSubDevice) return kAudioHardwareBadObjectError;
    if (gControl) {
        ZornAudioDiag *diag = (ZornAudioDiag *)((uint8_t *)gControl + ZORN_AUDIO_DIAG_OFFSET);
        diag->frames_total += 1;
        diag->where[1] |= (1u << idx);
    }
    pthread_mutex_lock(&gLock);
    OSStatus r = 0;
    if (gDevRunning[idx] == 0u) {
        if (idx == kDevSpeaker || idx == kDevReceiver) {
            if (connectService() || !gControl) {
                r = kAudioHardwareNotRunningError;
            } else {
                setHostClock();
                const uint32_t sel = (idx == kDevReceiver) ? ZornAudioStartReceiver : ZornAudioStartOutput;
                if (callService(sel) != KERN_SUCCESS) {
                    r = kAudioHardwareNotRunningError;
                } else {
                    const uint64_t host = mach_absolute_time();
                    const uint64_t anchor = gControl->out_anchor_host;
                    gSpeakerZeroOrigin = host > anchor ? (uint64_t)((Float64)(host - anchor) / gHostTicksPerFrame) : 0;
                    gSpeakerZeroSeed++;
                }
            }
        } else {
            gDevAnchor[idx] = mach_absolute_time();
            gDevPeriods[idx] = 0;
        }
    }
    if (!r) gDevRunning[idx]++;
    pthread_mutex_unlock(&gLock);
    return r;
}

static OSStatus StopIO(AudioServerPlugInDriverRef d, AudioObjectID o, UInt32 client) {
    (void)d; (void)client;
    UInt32 idx = 0, sub = 0;
    if (!decodeObj(o, &idx, &sub) || sub != kSubDevice) return kAudioHardwareBadObjectError;
    pthread_mutex_lock(&gLock);
    if (gDevRunning[idx] && --gDevRunning[idx] == 0u) {
        if (idx == kDevSpeaker) {
            (void)callService(ZornAudioStopOutput);
        } else if (idx == kDevReceiver) {
            (void)callService(ZornAudioStopReceiver);
        }
    }
    pthread_mutex_unlock(&gLock);
    return 0;
}

static OSStatus GetZeroTimeStamp(AudioServerPlugInDriverRef d, AudioObjectID o, UInt32 client,
                                 Float64 *sampleTime, UInt64 *hostTime, UInt64 *seed) {
    (void)d; (void)client;
    UInt32 idx = 0, sub = 0;
    if (!decodeObj(o, &idx, &sub) || sub != kSubDevice) return kAudioHardwareBadObjectError;
    const uint64_t now = mach_absolute_time();
    const Float64 period = gHostTicksPerFrame * kZeroPeriod;

    if (idx == kDevSpeaker || idx == kDevReceiver) {
        if (!gControl) return kAudioHardwareNotRunningError;
        uint32_t seq;
        uint64_t anchor;
        do {
            seq = gControl->out_seq;
            anchor = gControl->out_anchor_host;
        } while ((seq & 1u) || seq != gControl->out_seq);
        const uint64_t origin = anchor + (uint64_t)((Float64)gSpeakerZeroOrigin * gHostTicksPerFrame);
        const uint64_t wraps = now > origin ? (uint64_t)((Float64)(now - origin) / period) : 0;
        *sampleTime = (Float64)(gSpeakerZeroOrigin + wraps * kZeroPeriod);
        *hostTime = origin + (uint64_t)((Float64)wraps * period);
        *seed = 1u + seq / 2u + gSpeakerZeroSeed;
        return 0;
    }

    pthread_mutex_lock(&gLock);
    while (now >= gDevAnchor[idx] + (uint64_t)((Float64)(gDevPeriods[idx] + 1u) * period)) {
        gDevPeriods[idx]++;
    }
    *sampleTime = (Float64)(gDevPeriods[idx] * kZeroPeriod);
    *hostTime = gDevAnchor[idx] + (uint64_t)((Float64)gDevPeriods[idx] * period);
    *seed = 1u;
    pthread_mutex_unlock(&gLock);
    return 0;
}

static OSStatus WillDoIOOperation(AudioServerPlugInDriverRef d, AudioObjectID o, UInt32 client,
                                  UInt32 op, Boolean *will, Boolean *inPlace) {
    (void)d; (void)o; (void)client;
    *will = (op == kAudioServerPlugInIOOperationWriteMix || op == kAudioServerPlugInIOOperationReadInput);
    *inPlace = true;
    return 0;
}

static OSStatus BeginIOOperation(AudioServerPlugInDriverRef d, AudioObjectID o, UInt32 client,
                                 UInt32 op, UInt32 frames, const AudioServerPlugInIOCycleInfo *info) {
    (void)d; (void)o; (void)client; (void)op; (void)frames; (void)info;
    return 0;
}

static inline int16_t toS16Safe(Float32 v) {
    v *= 32767.0f;
    if (v > (Float32)ZORN_AUDIO_MAX_SAMPLE_S16) v = (Float32)ZORN_AUDIO_MAX_SAMPLE_S16;
    if (v < -(Float32)ZORN_AUDIO_MAX_SAMPLE_S16) v = -(Float32)ZORN_AUDIO_MAX_SAMPLE_S16;
    return (int16_t)v;
}

static inline int16_t toS16SafeReceiver(Float32 v) {
    v *= 32767.0f;
    if (v > (Float32)ZORN_AUDIO_MAX_RECEIVER_S16) v = (Float32)ZORN_AUDIO_MAX_RECEIVER_S16;
    if (v < -(Float32)ZORN_AUDIO_MAX_RECEIVER_S16) v = -(Float32)ZORN_AUDIO_MAX_RECEIVER_S16;
    return (int16_t)v;
}

static OSStatus DoIOOperation(AudioServerPlugInDriverRef d, AudioObjectID o, AudioObjectID stream,
                              UInt32 client, UInt32 op, UInt32 frames,
                              const AudioServerPlugInIOCycleInfo *info, void *main, void *secondary) {
    (void)d; (void)client; (void)secondary;
    UInt32 idx = 0, sub = 0, sidx = 0, ssub = 0;
    if (!decodeObj(o, &idx, &sub) || !decodeObj(stream, &sidx, &ssub) || !main) return 0;

    if (op == kAudioServerPlugInIOOperationWriteMix && ssub == kSubOutStream) {
        if ((sidx != kDevSpeaker && sidx != kDevReceiver) || !gControl || !gOut) return 0;
        const uint64_t host = mach_absolute_time();
        const uint64_t anchor = gControl->out_anchor_host;
        const int64_t nowFrames = host > anchor ? (int64_t)((Float64)(host - anchor) / gHostTicksPerFrame) : 0;
        ZornAudioDiag *diag = (ZornAudioDiag *)((uint8_t *)gControl + ZORN_AUDIO_DIAG_OFFSET);
        const int32_t ahead = (int32_t)((int64_t)info->mOutputTime.mSampleTime - nowFrames);
        const int32_t skew = (int32_t)((int64_t)info->mCurrentTime.mSampleTime - nowFrames);
        if (!diag->writes || skew < diag->skew_min) diag->skew_min = skew;
        if (!diag->writes || skew > diag->skew_max) diag->skew_max = skew;
        if (!diag->writes || ahead < diag->ahead_min) diag->ahead_min = ahead;
        if (!diag->writes || ahead > diag->ahead_max) diag->ahead_max = ahead;
        diag->io_frames = frames;
        diag->writes += 1;

        const Float32 *src = main;
        uint64_t t = (uint64_t)info->mOutputTime.mSampleTime;
        if (sidx == kDevReceiver) {
            const Float32 g = effectiveReceiverGain();
            Float32 peak = 0.0f;
            for (UInt32 i = 0; i < frames; ++i) {
                const Float32 v = fabsf(src[i]);
                if (v > peak) peak = v;
            }
            const UInt32 p = (UInt32)(fminf(peak, 1.0f) * 32767.0f);
            if (p > diag->mix_peak) diag->mix_peak = p;
            for (UInt32 i = 0; i < frames; ++i, ++t) {
                int16_t *dst = gOut + 2u * (t % ZORN_AUDIO_RING_FRAMES);
                dst[0] = toS16SafeReceiver((Float32)dst[0] / 32767.0f + src[i] * g);
                if (!gDevRunning[kDevSpeaker]) dst[1] = 0;
            }
        } else {
            const Float32 g = effectiveSpeakerGain();
            Float32 peak = 0.0f;
            for (UInt32 i = 0; i < 2u * frames; ++i) {
                const Float32 v = fabsf(src[i]);
                if (v > peak) peak = v;
            }
            const UInt32 p = (UInt32)(fminf(peak, 1.0f) * 32767.0f);
            if (p > diag->mix_peak) diag->mix_peak = p;

            for (UInt32 i = 0; i < frames; ++i, ++t) {
                int16_t *dst = gOut + 2u * (t % ZORN_AUDIO_RING_FRAMES);
                dst[0] = toS16Safe((Float32)dst[0] / 32767.0f + src[2u * i] * g);
                dst[1] = toS16Safe((Float32)dst[1] / 32767.0f + src[2u * i + 1u] * g);
            }
        }
        if (t > gControl->out_written) gControl->out_written = t;
        gControl->out_written_host = host;
    } else if (op == kAudioServerPlugInIOOperationReadInput && ssub == kSubInStream) {
        memset(main, 0, (size_t)frames * kBuiltInDevs[sidx].inChannels * sizeof(Float32));
    }
    return 0;
}

static OSStatus EndIOOperation(AudioServerPlugInDriverRef d, AudioObjectID o, UInt32 client,
                               UInt32 op, UInt32 frames, const AudioServerPlugInIOCycleInfo *info) {
    (void)d; (void)o; (void)client; (void)op; (void)frames; (void)info;
    return 0;
}

static AudioServerPlugInDriverInterface gInterface = {
    NULL, QueryInterface, AddRef, Release, Initialize, CreateDevice, DestroyDevice,
    AddDeviceClient, RemoveDeviceClient, PerformDeviceConfigurationChange, AbortDeviceConfigurationChange,
    HasProperty, IsPropertySettable, GetPropertyDataSize, GetPropertyData, SetPropertyData,
    StartIO, StopIO, GetZeroTimeStamp, WillDoIOOperation, BeginIOOperation, DoIOOperation, EndIOOperation,
};
static AudioServerPlugInDriverInterface *gInterfacePtr = &gInterface;

static HRESULT QueryInterface(void *self, REFIID uuid, LPVOID *out) {
    CFUUIDRef requested = CFUUIDCreateFromUUIDBytes(NULL, uuid);
    HRESULT r = E_NOINTERFACE;
    if (CFEqual(requested, IUnknownUUID) || CFEqual(requested, kAudioServerPlugInDriverInterfaceUUID)) {
        AddRef(self);
        *out = &gInterfacePtr;
        r = S_OK;
    }
    CFRelease(requested);
    return r;
}

__attribute__((visibility("default"))) void *ZornAudio_Create(CFAllocatorRef allocator, CFUUIDRef type) {
    (void)allocator;
    if (!CFEqual(type, kAudioServerPlugInTypeUUID)) return NULL;
    if (!gHostTicksPerFrame) {
        mach_timebase_info_data_t tb;
        mach_timebase_info(&tb);
        gHostTicksPerFrame = 1e9 / kRate * tb.denom / tb.numer;
    }
    return &gInterfacePtr;
}
