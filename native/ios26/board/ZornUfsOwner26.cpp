#include "ZornGpuEarly252.h"
#include "ZornPresentTrace245.h"
#include "ZornKnownPresent247.h"
extern "C" void zorn26_native_known_image_observation(unsigned (&)[32]);
extern "C" void zorn26_native_kernel_client_observation(unsigned (&)[40]);

extern "C" void zorn26_native_runtime_observation(unsigned (&)[24]);
extern "C" void zorn26_native_bootstrap_observation(unsigned (&)[16]);
extern "C" void zorn26_native_zap_context(unsigned (&)[12]);
extern "C" void zorn26_native_zap_observation(unsigned (&)[14]);
extern "C" void zorn26_native_cp_observation(unsigned (&)[8]);
#include "ZornUsbCdcProbe26.h"
#include <stdint.h>
#include <kern/processor.h>
#include <mach/machine.h>
#include <machine/machine_routines.h>
#include <mach/processor_info.h>
extern uint32_t processor_avail_count;
extern "C" kern_return_t processor_info(processor_t, processor_flavor_t, host_t *,
    processor_info_t, mach_msg_type_number_t *);
#include "ZornSBOut26.h"
#include "ZornSBReason26.h"
#include "ZornOSFiles26.h"
#include "ZornOSAnalytics26.h"
#include "ZornOrdinaryLog26.h"
#include "ZornReporterFiles26.h"
#include "ZornCorpseNotify26.h"
#include "ZornCrashDelivery26.h"
#include "ZornCrashReport26.h"
#include "ZornCrashMessageFormat26.h"
#include "ZornSBLifecycle26.h"
// SPDX-License-Identifier: BSD-2-Clause-Patent
#include "ZornUfsOwner26.h"
extern "C" void zorn26_publish_apps_display_aperture338();
#include "ZornPresenterStartup26.h"
#include "ZornFramebufferProgress26.h"
#include "ZornTouchTrialSnapshot26.h"
#include "ZornTouchPlatformStart26.h"
#include "ZornGen7PlatformBoardStart26.h"
#include "ZornGen7RegistryStartup26.h"
extern "C" bool zorn26_gpu_platform_startup_result26(ZornGen7RegistryStartupResult26 &);
static_assert(__is_trivially_copyable(ZornGen7RegistryStartupResult26),"Completed result snapshot must remain a plain CPU copy");
#include "ZornHfsImage26.h"

OSDefineMetaClassAndStructors(ZornUfsOwner26, OSObject);
namespace {
// Source-local exclusion only. Never cleared: uncertain partial controller
// state and every created owner/context/resource stay retained permanently.
ZornUfsOwner26 *volatile preparationOwner = nullptr;
ZornUfsOwner26 *volatile rootLookupOwner = nullptr;
}

IOReturn ZornUfsOwner26::create(OSObject &actualPlatformOwner,
                               OSObject &actualTraceOwner,
                               ZornUfsCore26::Trace actualTrace,
                               ZornUfsOwner26 *&output) {
    if (output || !actualTrace) return kIOReturnBadArgument;
    auto *owner = new ZornUfsOwner26;
    if (!owner) return kIOReturnNoMemory;
    if (!owner->init()) { owner->release(); return kIOReturnError; }
    owner->retain(); // pin before any partially constructed state escapes
    actualPlatformOwner.retain();
    actualTraceOwner.retain();
    owner->platformOwner_ = &actualPlatformOwner;
    owner->traceOwner_ = &actualTraceOwner;
    owner->trace_ = actualTrace;
    output = owner;
    owner->status_.phase = Phase::Retained;
    owner->gate_ = IOLockAlloc();
    return owner->gate_ ? kIOReturnSuccess : kIOReturnNoMemory;
}

bool ZornUfsOwner26::stageRoot(int index, uint64_t start, uint64_t bytes) {
    if (!gate_) return false;
    IOLockLock(gate_);
    if (stagingAttempted_ || status_.preparationAttempted || status_.rootAttempted) {
        IOLockUnlock(gate_); return false;
    }
    stagingAttempted_ = true;
    if (!ZornHfsImage26::window(index, start, bytes)) {
        IOLockUnlock(gate_); return false;
    }
    stagedIndex_ = index;
    stagedStart_ = start;
    stagedBytes_ = bytes;
    // Publication borrows the same already self-pinned owner. No new object,
    // callback lifetime, cleanup, device claim or hardware-ready state.
    if (!__sync_bool_compare_and_swap(&rootLookupOwner,
                                      static_cast<ZornUfsOwner26 *>(nullptr), this)) {
        IOLockUnlock(gate_); return false;
    }
    stagingPublished_ = true;
    IOLockUnlock(gate_);
    return true;
}

#include "ZornButtons26.inc"
#include "ZornWifi26.inc"
extern "C" {
void zorn26_iris_schedule(void);
extern volatile int32_t zorn_iris_stats[24];
extern char zorn_iris_fw_version[128];
extern volatile uint32_t zorn_vtpv_stats[4];
extern volatile uint32_t vt_paravirt_stage, vt_paravirt_opens, vt_paravirt_messages;
extern volatile uint32_t vt_host_frames_in, vt_host_frames_out, vt_host_errors;
}
extern "C" {
void zorn26_audio_schedule(void);
unsigned zorn_mpss_packet(char *line, unsigned cap);
extern volatile int32_t zorn_audio_stats[16];
extern volatile int32_t zorn_audio_svc_stats[8];
extern volatile int32_t native_adsp_stats[16];
extern volatile uint32_t zorn_audio_ar_diag[9];
extern char native_adsp_text[96];
void houji_adsp_glink_fifo(uint32_t out[4]);
const void *zorn_audio_diag(void);
}
#include "ZornStartupBrightness26.inc"
extern "C" void zorn26_boot_stage328(unsigned stage);

extern "C" void zorn_ufs_root_attach26(int index) {
    auto *owner = __atomic_load_n(&rootLookupOwner, __ATOMIC_ACQUIRE);
    if (!owner) return;
    IOLockLock(owner->gate_);
    if (!owner->stagingPublished_ || index != owner->stagedIndex_) {
        IOLockUnlock(owner->gate_); return;
    }
    const uint64_t start = owner->stagedStart_, bytes = owner->stagedBytes_;
    IOLockUnlock(owner->gate_);
    zorn26_boot_stage328(0xb7);
    const auto preparation = owner->prepare();
    if (preparation.phase != ZornUfsOwner26::Phase::Prepared) {
        if (preparation.initializerReturned) zorn26_boot_stage328(0xb9);
        return;
    }
    zorn26_boot_stage328(0xb8);
    // Repeated IOFindBSDRoot calls cannot repeat initialization or binding.
    // Every real partial/failure stays in the original owner's status.
    zorn26_buttons_schedule();
    zorn26_wifi_schedule();
    zorn26_iris_schedule();
    zorn26_audio_schedule();
    if (!zorn26_startup_dim10()) panic("K80 startup dim10 failed; independent recovery retained");
    const auto root = owner->bindRoot(index, start, bytes);
    // UFS has finished its APPs SMMU publication attempt and has
    // registered the original root successfully.
    // Touch creates its own worker and still checks the live mapping.
    if (root.rootBindReturned && root.phase == ZornUfsOwner26::Phase::RootRegistered)
        zorn26_touch_platform_start(IOService::getPlatform());
}

ZornUfsOwner26::Status ZornUfsOwner26::prepare() {
    if (!gate_ || !platformOwner_ || !traceOwner_ || !trace_)
        return readStatus();
    IOLockLock(gate_);
    if (status_.preparationAttempted) {
        const Status result = status_; IOLockUnlock(gate_); return result;
    }
    status_.preparationAttempted = true;
    if (!__sync_bool_compare_and_swap(&preparationOwner,
                                      static_cast<ZornUfsOwner26 *>(nullptr), this)) {
        status_.phase = Phase::ReservationRefused;
        const Status result = status_; IOLockUnlock(gate_); return result;
    }
    const auto &host = ZornUfsCore26::gHost;
    if (host.hcMap || host.smmuMap || host.hc || host.dma || host.virt ||
        host.phys || host.lock || host.ready || host.poisoned || host.smmu || host.cb) {
        status_.phase = Phase::ExistingTransport;
        const Status result = status_; IOLockUnlock(gate_); return result;
    }
    status_.phase = Phase::Preparing;
    IOLockUnlock(gate_);
    // Owner/status gate is released over the real initializer and trace.
    // All public mutating methods reject a second attempt or nonready phase.
    const char *reason = nullptr;
    ZornUfsCore26::PreparationObservation observation;
    const bool completed = ZornUfsCore26::hostBringUp(
        &reason, *traceOwner_, trace_, observation);
    if (completed) zorn26_publish_apps_display_aperture338();
    IOLockLock(gate_);
    status_.initializerReturned = true;
    status_.initializerSucceeded = completed;
    status_.originalFailureReason = reason;
    status_.preparation = observation;
    status_.phase = completed ? Phase::Prepared : Phase::PreparationFailed;
    const Status result = status_;
    IOLockUnlock(gate_);
    return result;
}

ZornUfsOwner26::Status ZornUfsOwner26::bindRoot(int index,
                                            uint64_t start, uint64_t bytes) {
    if (!gate_) return readStatus();
    IOLockLock(gate_);
    if (status_.phase != Phase::Prepared || status_.rootAttempted) {
        const Status result = status_; IOLockUnlock(gate_); return result;
    }
    status_.rootAttempted = true;
    status_.phase = Phase::RootConstruction;
    IOLockUnlock(gate_);
    ZornHfsRoot26 *actualRoot = nullptr;
    const IOReturn created = ZornHfsRoot26::create(*this, actualRoot);
    IOLockLock(gate_);
    root_ = actualRoot; // preserve even actual partial construction on failure
    status_.rootCreateReturned = true;
    status_.rootCreateResult = created;
    if (created != kIOReturnSuccess) {
        status_.phase = Phase::RootConstructionFailed;
        const Status result = status_; IOLockUnlock(gate_); return result;
    }
    status_.phase = Phase::RootBinding;
    IOLockUnlock(gate_);
    const auto actual = actualRoot->bind(index, start, bytes);
    IOLockLock(gate_);
    status_.root = actual;
    status_.rootBindReturned = true;
    status_.phase = actual.registrationReturned &&
        actual.phase == ZornHfsRoot26::Phase::Registered
        ? Phase::RootRegistered : Phase::RootRefused;
    const Status result = status_;
    IOLockUnlock(gate_);
    if (result.phase == Phase::RootRegistered) zorn26_boot_stage328(0xa3);
    return result;
}

ZornUfsOwner26::Status ZornUfsOwner26::readStatus() {
    if (!gate_) return status_;
    IOLockLock(gate_);
    const Status result = status_;
    IOLockUnlock(gate_);
    return result;
}

void ZornUfsOwner26::free() {
    // Only pre-init failure can reach here. Initialized owners self-pin before
    // retaining caller resources; no release/reset/unmap/rollback is supplied.
    OSObject::free();
}

#include "ZornPlatformRecordIo26.h"
#include "ZornPlatformRecordIdentity26.h"
#include "HoujiTerminal26.h"
#include <pexpert/pexpert.h>
#include <machine/machine_routines.h>
#include <kern/sched_prim.h>
// Called only by bsd_init after its actual vfs_mountroot returned zero.
// Existing owner/core and locks are reused;no new transport or callback owner.
extern "C" void zorn_ufs_root_mount_record26(int actualMountedDevice)
{
    int selected=0,root=0,header=0;
    if(!PE_parse_boot_argn("zorn26_root_mount_record",&selected,sizeof(selected)) || selected!=1)return;
    if(!PE_parse_boot_argn("zorn26_root",&root,sizeof(root)) || root!=1 ||
       (PE_parse_boot_argn("zorn26_root_record",&header,sizeof(header)) && header))return;
    if(!preemption_enabled() || ml_at_interrupt_context() || !ml_get_interrupts_enabled())return;
    auto *owner=__atomic_load_n(&rootLookupOwner,__ATOMIC_ACQUIRE);
    if(!owner)return;
    const auto actual=owner->readStatus();
    if(actual.phase!=ZornUfsOwner26::Phase::RootRegistered || !actual.rootBindReturned ||
       !actual.root.registrationReturned || actual.root.device==static_cast<dev_t>(-1) ||
       actual.root.device!=static_cast<dev_t>(actualMountedDevice))return;
    Hjt26Reason milestone={};
    hjt26_capture(&milestone,"K80 IOS26 actual vfs_mountroot returned zero; mounted rootdev matches registered UFS mdev; GPU not started",kZornPlatformRecordTrial);
    ZornUfsCore26::PlatformRecordObservation observation;
    const IOReturn raw=ZornUfsCore26::persistPlatformRecordOnce(milestone.record,observation);
    IOLog("K80 actual root-mount record: raw=%08x write-returned=%u readback-returned=%u matched=%u\n",raw,
        observation.writeReturned,observation.readbackReturned,observation.readbackMatched);
    if(raw!=kIOReturnSuccess)panic("K80 root-mount observation storage failed;resources retained;no retry");
}

// Actual PID1 load_init_program return only;not user-mode execution proof.
extern "C" void zorn_ufs_root_init_record26(int actualMountedDevice)
{
    int selected=0,root=0,header=0,mount=0;
    if(!PE_parse_boot_argn("zorn26_root_init_record",&selected,sizeof(selected)) || selected!=1)return;
    if(!PE_parse_boot_argn("zorn26_root",&root,sizeof(root)) || root!=1 ||
       (PE_parse_boot_argn("zorn26_root_record",&header,sizeof(header)) && header) ||
       (PE_parse_boot_argn("zorn26_root_mount_record",&mount,sizeof(mount)) && mount))return;
    if(!preemption_enabled() || ml_at_interrupt_context() || !ml_get_interrupts_enabled())return;
    auto *owner=__atomic_load_n(&rootLookupOwner,__ATOMIC_ACQUIRE);
    if(!owner)return;
    const auto actual=owner->readStatus();
    if(actual.phase!=ZornUfsOwner26::Phase::RootRegistered || !actual.rootBindReturned ||
       !actual.root.registrationReturned || actual.root.device==static_cast<dev_t>(-1) ||
       actual.root.device!=static_cast<dev_t>(actualMountedDevice))return;
    Hjt26Reason milestone={};
    hjt26_capture(&milestone,"K80 IOS26 PID1 image activation returned successfully; UFS rootdev matches registered mdev; user instructions and GPU not proven",kZornPlatformRecordTrial);
    ZornUfsCore26::PlatformRecordObservation observation;
    const IOReturn raw=ZornUfsCore26::persistPlatformRecordOnce(milestone.record,observation);
    IOLog("K80 actual PID1-image record: raw=%08x write-returned=%u readback-returned=%u matched=%u\n",raw,
        observation.writeReturned,observation.readbackReturned,observation.readbackMatched);
    if(raw!=kIOReturnSuccess)panic("K80 PID1-image observation storage failed;resources retained;no retry");
}

// Existing UFS one-page envelope, now sampled once after userland has had time
// to run. No I/O occurs in the syscall progress/event hooks themselves.
#include "ZornUserlandProgress26.h"
#include "ZornPresenterStartup26.h"
#include <kern/thread.h>
#include <kern/sched_prim.h>
#include "ZornThreadCensus26.h"
extern "C" void zorn26_display_thread_census(ZornThreadCensus26 *);
extern "C" uint32_t houji26_process_presence(const char *const *,unsigned);
extern "C" uint32_t zorn26_backboard_surface_starts(void);
extern "C" uint64_t zorn26_backboard_surface_first_create(void);
extern "C" uint64_t zorn26_backboard_surface_init(uint64_t *sizes);
extern "C" uint64_t zorn26_backboard_framebuffer_unsupported(void);
extern "C" uint32_t zorn26_software_accelerator_status(void);
static constexpr uint32_t zorn26_base64_size(uint32_t length)
{
    return 4 * ((length + 2) / 3);
}

// The caller provides zorn26_base64_size(length) bytes plus the terminator.
static void zorn26_base64_encode(char *output, const uint8_t *input, uint32_t length)
{
    static constexpr char alphabet[] =
        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    uint32_t offset = 0;
    for (; length - offset >= 3; offset += 3) {
        const uint32_t bits = (uint32_t(input[offset]) << 16)
            | (uint32_t(input[offset + 1]) << 8) | input[offset + 2];
        *output++ = alphabet[bits >> 18];
        *output++ = alphabet[(bits >> 12) & 63];
        *output++ = alphabet[(bits >> 6) & 63];
        *output++ = alphabet[bits & 63];
    }
    const uint32_t remaining = length - offset;
    if (remaining) {
        const uint32_t first = input[offset];
        const uint32_t second = remaining == 2 ? input[offset + 1] : 0;
        *output++ = alphabet[first >> 2];
        *output++ = alphabet[((first & 3) << 4) | (second >> 4)];
        *output++ = remaining == 2 ? alphabet[(second & 15) << 2] : '=';
        *output++ = '=';
    }
    *output = 0;
}

#include "ZornJournalWire248.h"

static void zorn_userland_progress_worker26(void *context,wait_result_t)
{
    auto *owner=static_cast<ZornUfsOwner26 *>(context);
    IOSleep(45000);
    const auto firstFramebuffer = zorn26_framebuffer_progress();
    ZornSBLifecycle26 firstSpringBoard{};
    zorn26_sb_snapshot(&firstSpringBoard);
    ZornSBLifecycle26 firstPosterBoard{};
    zorn26_pb_snapshot(&firstPosterBoard);
    ZornThreadCensus26 earlyPosterBoard{};
    zorn26_posterboard_thread_census(firstPosterBoard.pid, &earlyPosterBoard);
    IOSleep(105000);
    ZornUserlandProgress26 p{};
    const auto actual=owner->readStatus();
    if(actual.phase==ZornUfsOwner26::Phase::RootRegistered && zorn26_userland_progress_snapshot(&p)){
        const auto fb=zorn26_framebuffer_progress();
        ZornSBLifecycle26 sb{};zorn26_sb_snapshot(&sb);
        ZornSBLifecycle26 posterBoard{};
        zorn26_pb_snapshot(&posterBoard);
        ZornThreadCensus26 latePosterBoard{};
        zorn26_posterboard_thread_census(posterBoard.pid, &latePosterBoard);
        const uint32_t sourceMarkers=zorn26_pb_source_markers();
        ZornSBOut26 out{};zorn26_sbout_snapshot(&out);
        // Separate padding for each stream can add at most four encoded bytes.
        // The existing attempted-once gate gives this worker sole use of the scratch buffer.
        static char historyBuffer[zorn26_base64_size(ZornSBOutHistoryBytes26) + 4 + 2];
        const uint32_t stderrOffset = zorn26_sbout_history_offset(&out, 1);
        char *historyText[2] = {historyBuffer, historyBuffer + zorn26_base64_size(stderrOffset) + 1};
        char messageText[2][zorn26_base64_size(sizeof(out.channel[0].message)) + 1];
        for (unsigned channel = 0; channel < 2; ++channel) {
            const uint32_t offset = zorn26_sbout_history_offset(&out, channel);
            zorn26_base64_encode(historyText[channel], out.history + offset,
                                 zorn26_sbout_history_count(&out, channel));
            zorn26_base64_encode(messageText[channel], out.channel[channel].message,
                                 out.channel[channel].length);
        }
        // The existing atomic attempted-once scheduler admits only one worker.
        // Keep these fixed CPU diagnostic buffers out of its16KiB kernel stack.
        static char payload[ZornLogContextBytes26]{};
        const int payloadLength=snprintf(payload,sizeof(payload),"{\"routing\":[%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u],\"o\":[%u,%u,%u,%u,%u,%u,%u,%u,%u,%llu,%u,%u,%u,%u,%u,%u],\"e\":[%u,%u,%u,%u,%u,%u,%u,%u,%u,%llu,%u,%u,%u,%u,%u,%u],\"oh\":\"%s\",\"eh\":\"%s\",\"om\":\"%s\",\"em\":\"%s\",\"mo\":[%u,%u,%u,%u,%d,%u,%u,%d,%d,%lld,%d],\"me\":[%u,%u,%u,%u,%d,%u,%u,%d,%d,%lld,%d]}",
            out.reservations,out.reservationDrops,out.nativeErrors[0],out.nativeErrors[1],out.zeroReturns[0],out.zeroReturns[1],out.vectorSkips[0],out.vectorSkips[1],out.invalidAccept[0],out.invalidAccept[1],out.gaps[0],out.gaps[1],out.multiIov[0],out.multiIov[1],
            out.channel[0].probes,out.channel[0].writes,out.channel[0].copyErrors,out.channel[0].contention,out.channel[0].busy,out.channel[0].skipped,out.channel[0].priority,out.channel[0].truncated,out.channel[0].length,out.channel[0].nativeBytes,out.channel[0].historyLength,out.channel[0].historyTruncated,out.channel[0].redactions,out.channel[0].deniedLines,out.channel[0].partialLine,out.channel[0].overflowLines,
            out.channel[1].probes,out.channel[1].writes,out.channel[1].copyErrors,out.channel[1].contention,out.channel[1].busy,out.channel[1].skipped,out.channel[1].priority,out.channel[1].truncated,out.channel[1].length,out.channel[1].nativeBytes,out.channel[1].historyLength,out.channel[1].historyTruncated,out.channel[1].redactions,out.channel[1].deniedLines,out.channel[1].partialLine,out.channel[1].overflowLines,historyText[0],historyText[1],messageText[0],messageText[1],
            out.metadata[0].skip[0],out.metadata[0].skip[1],out.metadata[0].skip[2],out.metadata[0].skip[3],out.metadata[0].lastIov,out.metadata[0].firstState,out.metadata[0].firstReason,out.metadata[0].firstIov,out.metadata[0].firstType,out.metadata[0].firstAccepted,out.metadata[0].firstError,out.metadata[1].skip[0],out.metadata[1].skip[1],out.metadata[1].skip[2],out.metadata[1].skip[3],out.metadata[1].lastIov,out.metadata[1].firstState,out.metadata[1].firstReason,out.metadata[1].firstIov,out.metadata[1].firstType,out.metadata[1].firstAccepted,out.metadata[1].firstError);
        char text[512]{};
        const int prefixLength=snprintf(text,sizeof(text),"K80 posterwait150: u=%llu/%llu/%u/%d sb=%d/%u/%d/%u/%llx frame=%u/%llu/%llu/%03x early=%d/%u/%u/%llu/%llu/%03x pb=%u/%d/%u/%d/%u/%d/%u/%d/%u/%llx/%x wait=%u/%u/%u/%u/%u/%u/%u/%u/%llx,%u/%u/%u/%u/%u/%u/%u/%u/%llx payload=%d; actual PID1 EL0; GPU off",p.entries,p.returns,p.stock_main,p.error,sb.pid,sb.exitState,sb.exitStatus,sb.exitNamespace,sb.exitCode,fb.backboardSwapEnds,fb.queued,fb.pixelCopies,fb.firstFrameStages,
            firstSpringBoard.pid, firstSpringBoard.exitState, firstFramebuffer.backboardSwapEnds,
            firstFramebuffer.queued, firstFramebuffer.pixelCopies, firstFramebuffer.firstFrameStages,
            posterBoard.attempts, posterBoard.pid, posterBoard.activationState, posterBoard.activationResult,
            posterBoard.spawnState, posterBoard.spawnResult, posterBoard.exitState, posterBoard.exitStatus,
            posterBoard.exitNamespace, posterBoard.exitCode, sourceMarkers,
            earlyPosterBoard.present, earlyPosterBoard.active, earlyPosterBoard.total,
            earlyPosterBoard.sampled, earlyPosterBoard.runnable, earlyPosterBoard.waiting,
            earlyPosterBoard.portReceive, earlyPosterBoard.truncated, earlyPosterBoard.waitHints,
            latePosterBoard.present, latePosterBoard.active, latePosterBoard.total,
            latePosterBoard.sampled, latePosterBoard.runnable, latePosterBoard.waiting,
            latePosterBoard.portReceive, latePosterBoard.truncated, latePosterBoard.waitHints,
            payloadLength);
        static ZornLogContextRecord26 contextRecord{};
        if(payloadLength<=0||payloadLength>=(int)sizeof(payload)||prefixLength<=0||prefixLength>=(int)sizeof(text)||!zorn26_log_context_init(&contextRecord,kZornPlatformRecordTrial,(const uint8_t*)payload,(uint32_t)payloadLength)) {
            owner->release();(void)thread_terminate(current_thread());panic("K80 invalid standard output context returned");
        }
        Hjt26Reason milestone={};hjt26_capture(&milestone,text,kZornPlatformRecordTrial);
        ZornUfsCore26::PlatformRecordObservation observed;
        const auto raw=ZornUfsCore26::persistPlatformRecordWithContextOnce(milestone.record,contextRecord,observed);
        IOLog("K80 userland standard output snapshot raw=%08x write=%u read=%u matched=%u\n",raw,observed.writeReturned,observed.readbackReturned,observed.readbackMatched);
        // Observation failure is reported once; it does not kill PID1.
        // The existing UFS core retains/quarantines uncertain hardware state.
    }
    owner->release();
    (void)thread_terminate(current_thread());panic("K80 userland progress worker returned");
}
// The RSC path can retain the composition gate while a native call is in
// flight. This one-shot diagnostic therefore reads only the atomic CPU stage,
// from the same real root-owner worker context as the retained progress path.
static bool zorn_cpu_load_sample26(processor_t processor, processor_cpu_load_info_data_t &load)
{
    host_t host = HOST_NULL;
    mach_msg_type_number_t count = PROCESSOR_CPU_LOAD_INFO_COUNT;
    const auto result = processor_info(processor, PROCESSOR_CPU_LOAD_INFO, &host,
        reinterpret_cast<processor_info_t>(&load), &count);
    return result == KERN_SUCCESS && count == PROCESSOR_CPU_LOAD_INFO_COUNT;
}

// Copy the completed startup result after the existing GPU worker publishes it.
extern "C" uint64_t zorn26_gmu_context_irq_snapshot();
extern "C" unsigned zorn26_gmu_context_irq_readback();
extern "C" unsigned zorn26_gmu_stream_activation_snapshot();

static int zorn_gpu_checkpoint26(char *text, size_t capacity)
{
    unsigned enabled = 0;
    if (!PE_parse_boot_argn("zorn26_gpu_guarded_smmu_reserve", &enabled, sizeof(enabled)) ||
        enabled != 1) return 0;
    auto *result = static_cast<ZornGen7RegistryStartupResult26 *>(
        IOMallocZero(sizeof(ZornGen7RegistryStartupResult26)));
    if (!result) return snprintf(text, capacity, "; gpu=alloc");
    int length;
    if (zorn26_gpu_platform_startup_result26(*result)) {
        const auto &reservation = result->endpointReservation;
        length = snprintf(text, capacity, "; gpu=%u/%x,%u/%x,%u/%u/%u/%llx",
            unsigned(result->registerMappingsReturned), unsigned(result->registerMappingsReturn),
            unsigned(result->domainProbeReturned), unsigned(result->domainProbeReturn),
            unsigned(result->endpointReservationReturned), unsigned(reservation.disposition),
            unsigned(reservation.domain), static_cast<unsigned long long>(reservation.raw_status));
        if (length > 0 && size_t(length) < capacity) {
            const int context = snprintf(text + length, capacity - length, ",%u/%x,%u/%x/%u/%x,%u/%x,%u/%x/%u/%x",
                unsigned(result->contextViewsReturned), unsigned(result->contextViewsReturn),
                unsigned(result->gmuColdClocksReturned), unsigned(result->gmuColdClocksReturn),
                unsigned(result->nativeGmuClockResult.source_return_available),
                unsigned(result->nativeGmuClockResult.source_return),
                unsigned(result->gmuAhbReturned), unsigned(result->gmuAhbReturn),
                unsigned(result->cxTimerReturned), unsigned(result->cxTimerReturn),
                unsigned(result->nativeCxTimerResult.samples), unsigned(result->nativeCxTimerResult.assessment));
            if (context <= 0 || size_t(context) >= capacity - length) length = int(capacity);
            else length += context;
            if (size_t(length) < capacity) {
                const auto &irq = result->nativeGlobalSmmuIrq;
                const unsigned state = unsigned(result->nativeGlobalSmmuIrqReturned) |
                    (unsigned(irq.io_bound) << 1) | (unsigned(irq.cfg_after_returned) << 2) |
                    (unsigned(irq.registered_masked) << 3);
                const int written = snprintf(text + length, capacity - length, ",i=%x/%x/%u",
                    state, result->nativeGlobalSmmuIrqReturned ? unsigned(result->nativeGlobalSmmuIrqReturn) : 0u,
                    irq.registered_masked ? unsigned(irq.intid) : 0u);
                length = written < 0 ? int(capacity) : length + written;
            }
            if (size_t(length) < capacity) {
                const auto &control = result->nativeGlobalSmmuIrq.control;
                const unsigned state = unsigned(control.attempted) |
                    (unsigned(control.cr0_before_returned) << 1) |
                    (unsigned(control.active_controller) << 2) |
                    (unsigned(control.gfsr_returned) << 3) |
                    (unsigned(control.sync_write_returned) << 4) |
                    (unsigned(control.cr0_write_returned) << 5) |
                    (unsigned(control.cr0_readback_returned) << 6) |
                    (unsigned(control.arm_returned) << 7) |
                    (unsigned(control.complete) << 8);
                const int written = snprintf(text + length, capacity - length,
                    ",a=%x/%x/%x/%x/%u/%x", state, control.cr0_before,
                    control.cr0_readback, control.gfsr, control.sync_reads, control.sync_status);
                length = written < 0 ? int(capacity) : length + written;
            }
            if (size_t(length) < capacity) {
                const uint64_t context = zorn26_gmu_context_irq_snapshot() |
                    (uint64_t(zorn26_gmu_context_irq_readback()) << 32);
                const int written = snprintf(text + length, capacity - length, ",g=%llx,l=%x",
                    static_cast<unsigned long long>(context),zorn26_gmu_stream_activation_snapshot());
                length = written < 0 ? int(capacity) : length + written;
            }
            if (size_t(length) < capacity) {
                const unsigned returned = unsigned(result->rootPagesReturned) |
                    (unsigned(result->sparseArenasReturned) << 1) |
                    (unsigned(result->gmuImageReturned) << 2) |
                    (unsigned(result->gmuFirmwareSeedReturned) << 3) |
                    (unsigned(result->gmuFirmwareHoldsReturned) << 4);
                const int written = snprintf(text + length, capacity - length, ",t=%u/%x/%x/%x/%x/%x",
                    returned, result->rootPagesReturned ? unsigned(result->rootPagesReturn) : 0u,
                    result->sparseArenasReturned ? unsigned(result->sparseArenasReturn) : 0u,
                    result->gmuImageReturned ? unsigned(result->gmuImageReturn) : 0u,
                    result->gmuFirmwareSeedReturned ? unsigned(result->gmuFirmwareSeedReturn) : 0u,
                    result->gmuFirmwareHoldsReturned ? unsigned(result->gmuFirmwareHoldsReturn) : 0u);
                length = written < 0 ? int(capacity) : length + written;
            }

        }
    } else {
        length = snprintf(text, capacity, "; gpu=pending");
    }
    IOFree(result, sizeof(*result));
    return length;
}

extern "C" vm_offset_t ml_io_map(vm_offset_t physical, vm_size_t size);

#include "ZornPanicPacket236.h"
extern "C" int zorn26_cdc_dma_allocate(vm_offset_t *va, uint64_t *pa, unsigned bytes, unsigned bits)
{
    static IOBufferMemoryDescriptor *owner;
    if (owner || bytes != ZornCdcDmaBytes236 || bits < 36 || bits > 64) return 0;
    auto memory = IOBufferMemoryDescriptor::inTaskWithOptions(kernel_task,
        IOOptionBits(kIODirectionInOut) | IOOptionBits(kIOMemoryPhysicallyContiguous) |
        IOOptionBits(kIOMemoryMapperNone), bytes, 0x4000);
    if (!memory) return 0;
    IOByteCount contiguous = 0;
    const auto physical = memory->getPhysicalSegment(0, &contiguous, kIOMemoryMapperNone);
    auto *buffer = memory->getBytesNoCopy();
    if (!physical || (physical & 0x3fff) || contiguous < bytes || !buffer ||
        physical > UINT64_MAX - (bytes - 1) ||
        (bits < 64 && physical + bytes - 1 >= (uint64_t(1) << bits))) {
        return 0;
    }
    bzero(buffer, bytes);
    owner = memory.detach();
    *pa = physical;
    *va = reinterpret_cast<vm_offset_t>(buffer);
    return 1;
}

extern "C" unsigned zorn26_cdc_run(vm_offset_t, const char *, unsigned);
extern "C" void zorn26_cdc_status(unsigned *, unsigned *, unsigned *, unsigned *, uint32_t *, uint32_t *);

extern "C" uint64_t zorn26_native_gmu_irq_observed();
extern "C" uint32_t zorn26_native_gmu_armed();
extern "C" uint32_t zorn26_native_cm3_observation();
extern "C" uint32_t zorn26_native_pdc_rsc_observation();
extern "C" uint32_t zorn26_native_hfi_control_observation();
extern "C" void zorn26_native_hfi_query_observation(uint32_t (&)[5]);
extern "C" void zorn26_native_hfi_perf_observation(uint32_t (&)[5]);
extern "C" void zorn26_native_hfi_bw_observation(uint32_t (&)[5]);
extern "C" void zorn26_native_hfi_core_observation(uint32_t (&)[4]);
extern "C" void zorn26_native_hfi_dcvs_observation(uint32_t (&)[5]);
extern "C" uint32_t zorn26_native_gpu_tables_observation();
extern "C" uint32_t zorn26_native_qos_observation();
extern "C" bool zorn26_cx_scm_read_status(uint64_t *);

extern "C" uint32_t zorn26_host_mmu_preflight_observation();
extern "C" uint32_t zorn26_host_actlr_observation(unsigned);
extern "C" uint32_t zorn26_host_context_observation(unsigned);
extern "C" uint32_t zorn26_host_stream_observation();
extern "C" uint32_t zorn26_host_stream_trace(unsigned);
extern "C" void zorn26_native_gpu_oob_observation(uint32_t (&)[5]);
extern "C" void zorn26_native_gpu_start_observation(uint32_t (&)[5]);
extern "C" void zorn26_native_code_bind_observation(uint32_t (&)[4]);
extern "C" void zorn26_native_gx_registers_observation(uint32_t (&)[6]);
extern "C" void zorn26_native_gpu_irq_observation(uint32_t (&)[4]);
#include "ZornApplicationObservation26.h"
#include "ZornMapGate222.h"
extern "C" uint64_t zorn26_native_application_publication();
static __attribute__((unused)) void zorn_gpu_cdc_checkpoint26(const char *body, unsigned smr)
{
    unsigned enabled = 0;
    if (!PE_parse_boot_argn("zorn26_gpu_cdc", &enabled, sizeof(enabled)) || enabled != 1) return;
    const char *gpu = body;
    while (*gpu && strncmp(gpu, "; gpu=", 6)) ++gpu;
    if (!*gpu) return;
    ZornApplicationObservation26 application{};
    if(smr==88){
        // Publication is after150s. Observe at most10s for intermediate progress;
        // do not postpone CDC for100s when the client has not reachedphase11.
        // The independent300s watchdog and GPU/client operations are unchanged.
        for(unsigned i=0;i<40;++i){
            if(zorn26_application_snapshot(&application) && application.reportTerminal){
                IOSleep(2000);(void)zorn26_application_snapshot(&application);break;
            }
            IOSleep(250);
        }
        (void)zorn26_application_snapshot(&application);
    }
    char line[4096];
    int length = snprintf(line, sizeof(line), "K80 GPU CDC beb8462c4ca545faace869cf8996bca2 %s,m=%u\r\n", gpu + 2, smr);
    if (length <= 0 || size_t(length) >= sizeof(line)) return;
    uint64_t scmStatus=0;
    if(zorn26_cx_scm_read_status(&scmStatus)){
        const int appended=snprintf(line+length-2,sizeof(line)-size_t(length-2),",s=%016llx\r\n",
            static_cast<unsigned long long>(scmStatus));
        if(appended<0 || size_t(appended)>=sizeof(line)-size_t(length-2))return;
        length+=appended-2;
    }
        struct Registers {
            vm_offset_t dwc = 0;
            vm_offset_t map(vm_offset_t address, vm_size_t size) {
                auto mapping = ml_io_map(address, size);
                if (address == 0x0a600000) dwc = mapping;
                return mapping;
            }
            uint32_t read(vm_offset_t address, unsigned offset) { return ml_io_read32(address + offset); }
        } regs;
        ZornUsbCdcProbe26::Snapshot state{};
        const auto result = ZornUsbCdcProbe26::inspect(regs, state);
    if (result == ZornUsbCdcProbe26::Result::IdentityRoute) {
        if(smr>=21){
            const int appended=snprintf(line+length-2,sizeof(line)-size_t(length-2),
                ",j=%016llx\r\n",static_cast<unsigned long long>(zorn26_native_gmu_irq_observed()));
            if(appended<0 || size_t(appended)>=sizeof(line)-size_t(length-2))return;
            length+=appended-2;
        }
        if(smr>=31){
            const int appended=snprintf(line+length-2,sizeof(line)-size_t(length-2),
                ",q=%08x\r\n",zorn26_native_qos_observation());
            if(appended<0 || size_t(appended)>=sizeof(line)-size_t(length-2))return;
            length+=appended-2;
        }
        if(smr>=33){
            const int appended=snprintf(line+length-2,sizeof(line)-size_t(length-2),
                ",a=%x\r\n",zorn26_native_gmu_armed());
            if(appended<0 || size_t(appended)>=sizeof(line)-size_t(length-2))return;
            length+=appended-2;
        }
        if(smr>=37){
            const int appended=snprintf(line+length-2,sizeof(line)-size_t(length-2),
                ",c=%08x\r\n",zorn26_native_cm3_observation());
            if(appended<0 || size_t(appended)>=sizeof(line)-size_t(length-2))return;
            length+=appended-2;
        }
        if(smr>=39){
            const int appended=snprintf(line+length-2,sizeof(line)-size_t(length-2),
                ",p=%08x\r\n",zorn26_native_pdc_rsc_observation());
            if(appended<0 || size_t(appended)>=sizeof(line)-size_t(length-2))return;
            length+=appended-2;
        }
        if(smr>=41){
            const int appended=snprintf(line+length-2,sizeof(line)-size_t(length-2),
                ",h=%08x\r\n",zorn26_native_hfi_control_observation());
            if(appended<0 || size_t(appended)>=sizeof(line)-size_t(length-2))return;
            length+=appended-2;
        }
        if(smr>=43){
            uint32_t query[5]{};
            zorn26_native_hfi_query_observation(query);
            const int appended=snprintf(line+length-2,sizeof(line)-size_t(length-2),
                ",e=%08x/%08x/%08x/%08x/%08x\r\n",
                query[0],query[1],query[2],query[3],query[4]);
            if(appended<0 || size_t(appended)>=sizeof(line)-size_t(length-2))return;
            length+=appended-2;
        }
        if(smr>=45){
            uint32_t perf[5]{};
            zorn26_native_hfi_perf_observation(perf);
            const int appended=snprintf(line+length-2,sizeof(line)-size_t(length-2),
                ",f=%08x/%08x/%08x/%08x/%08x\r\n",
                perf[0],perf[1],perf[2],perf[3],perf[4]);
            if(appended<0 || size_t(appended)>=sizeof(line)-size_t(length-2))return;
            length+=appended-2;
        }
        if(smr>=47){
            uint32_t bw[5]{};
            zorn26_native_hfi_bw_observation(bw);
            const int appended=snprintf(line+length-2,sizeof(line)-size_t(length-2),
                ",b=%08x/%08x/%08x/%08x/%08x\r\n",
                bw[0],bw[1],bw[2],bw[3],bw[4]);
            if(appended<0 || size_t(appended)>=sizeof(line)-size_t(length-2))return;
            length+=appended-2;
        }
        if(smr>=49){
            uint32_t core[4]{};
            zorn26_native_hfi_core_observation(core);
            const int appended=snprintf(line+length-2,sizeof(line)-size_t(length-2),
                ",k=%08x/%08x/%08x/%08x\r\n",core[0],core[1],core[2],core[3]);
            if(appended<0 || size_t(appended)>=sizeof(line)-size_t(length-2))return;
            length+=appended-2;
        }
        if(smr>=51){
            uint32_t dcvs[5]{};
            zorn26_native_hfi_dcvs_observation(dcvs);
            const int appended=snprintf(line+length-2,sizeof(line)-size_t(length-2),
                ",d=%08x/%08x/%08x/%08x/%08x\r\n",
                dcvs[0],dcvs[1],dcvs[2],dcvs[3],dcvs[4]);
            if(appended<0 || size_t(appended)>=sizeof(line)-size_t(length-2))return;
            length+=appended-2;
        }
        if(smr>=53){
            const int appended=snprintf(line+length-2,sizeof(line)-size_t(length-2),
                ",v=%08x\r\n",zorn26_native_gpu_tables_observation());
            if(appended<0 || size_t(appended)>=sizeof(line)-size_t(length-2))return;
            length+=appended-2;
        }
        if(smr>=55){
            const int appended=snprintf(line+length-2,sizeof(line)-size_t(length-2),
                ",w=%08x\r\n",zorn26_host_mmu_preflight_observation());
            if(appended<0 || size_t(appended)>=sizeof(line)-size_t(length-2))return;
            length+=appended-2;
        }
        if(smr>=63){
            const int appended=snprintf(line+length-2,sizeof(line)-size_t(length-2),
                ",x=%08x/%08x,y=%08x/%08x,z=%08x,u=%08x/%08x\r\n",zorn26_host_actlr_observation(0),
                zorn26_host_actlr_observation(1),zorn26_host_context_observation(0),
                zorn26_host_context_observation(1),zorn26_host_stream_observation(),
                zorn26_host_stream_trace(0),zorn26_host_stream_trace(1));
            if(appended<0 || size_t(appended)>=sizeof(line)-size_t(length-2))return;
            length+=appended-2;
        }
        if(smr>=65){
            uint32_t oob[5]{};
            zorn26_native_gpu_oob_observation(oob);
            const int appended=snprintf(line+length-2,sizeof(line)-size_t(length-2),
                ",o=%08x/%08x/%08x/%08x/%08x\r\n",oob[0],oob[1],oob[2],oob[3],oob[4]);
            if(appended<0 || size_t(appended)>=sizeof(line)-size_t(length-2))return;
            length+=appended-2;
        }
        if(smr>=67){
            uint32_t start[5]{};
            zorn26_native_gpu_start_observation(start);
            const int appended=snprintf(line+length-2,sizeof(line)-size_t(length-2),
                ",t=%08x/%08x/%08x/%08x/%08x\r\n",start[0],start[1],start[2],start[3],start[4]);
            if(appended<0 || size_t(appended)>=sizeof(line)-size_t(length-2))return;
            length+=appended-2;
        }
        if(smr>=69){
            uint32_t code[4]{};
            zorn26_native_code_bind_observation(code);
            const int appended=snprintf(line+length-2,sizeof(line)-size_t(length-2),
                ",n=%08x/%08x/%08x/%08x\r\n",code[0],code[1],code[2],code[3]);
            if(appended<0 || size_t(appended)>=sizeof(line)-size_t(length-2))return;
            length+=appended-2;
        }
        if(smr>=71){
            uint32_t gx[6]{};zorn26_native_gx_registers_observation(gx);
            const int appended=snprintf(line+length-2,sizeof(line)-size_t(length-2),
                ",r=%08x/%08x/%08x/%08x/%08x/%08x\r\n",gx[0],gx[1],gx[2],gx[3],gx[4],gx[5]);
            if(appended<0 || size_t(appended)>=sizeof(line)-size_t(length-2))return;
            length+=appended-2;
        }
        if(smr>=73){
            uint32_t irq[4]{};zorn26_native_gpu_irq_observation(irq);
            const int appended=snprintf(line+length-2,sizeof(line)-size_t(length-2),
                ",i=%08x/%08x/%08x/%08x\r\n",irq[0],irq[1],irq[2],irq[3]);
            if(appended<0 || size_t(appended)>=sizeof(line)-size_t(length-2))return;
            length+=appended-2;
        }
        if(smr>=75){
            uint32_t cp[8]{};zorn26_native_cp_observation(cp);
            const int appended=snprintf(line+length-2,sizeof(line)-size_t(length-2),
                ",cp=%08x/%08x/%08x/%08x/%08x/%08x/%08x/%08x\r\n",cp[0],cp[1],cp[2],cp[3],cp[4],cp[5],cp[6],cp[7]);
            if(appended<0 || size_t(appended)>=sizeof(line)-size_t(length-2))return;
            length+=appended-2;
        }
        if(smr>=77){
            uint32_t zp[14]{};zorn26_native_zap_observation(zp);
            const int appended=snprintf(line+length-2,sizeof(line)-size_t(length-2),
                ",zp=%08x/%08x/%08x/%08x/%08x/%08x/%08x/%08x/%08x/%08x/%08x/%08x/%08x/%08x\r\n",
                zp[0],zp[1],zp[2],zp[3],zp[4],zp[5],zp[6],zp[7],zp[8],zp[9],zp[10],zp[11],zp[12],zp[13]);
            if(appended<0 || size_t(appended)>=sizeof(line)-size_t(length-2))return;
            length+=appended-2;
        }
        if(smr>=77){
            uint32_t sc[12]{};zorn26_native_zap_context(sc);
            const int appended=snprintf(line+length-2,sizeof(line)-size_t(length-2),
                ",sc=%08x/%08x/%08x/%08x/%08x/%08x/%08x/%08x/%08x/%08x/%08x/%08x\r\n",
                sc[0],sc[1],sc[2],sc[3],sc[4],sc[5],sc[6],sc[7],sc[8],sc[9],sc[10],sc[11]);
            if(appended<0 || size_t(appended)>=sizeof(line)-size_t(length-2))return;
            length+=appended-2;
        }
        if(smr>=79){
            uint32_t bf[16]{};zorn26_native_bootstrap_observation(bf);
            const int appended=snprintf(line+length-2,sizeof(line)-size_t(length-2),
                ",bf=%08x/%08x/%08x/%08x/%08x/%08x/%08x/%08x/%08x/%08x/%08x/%08x/%08x/%08x/%08x/%08x\r\n",
                bf[0],bf[1],bf[2],bf[3],bf[4],bf[5],bf[6],bf[7],bf[8],bf[9],bf[10],bf[11],bf[12],bf[13],bf[14],bf[15]);
            if(appended<0 || size_t(appended)>=sizeof(line)-size_t(length-2))return;
            length+=appended-2;
        }
        if(smr>=81){
            uint32_t rt[24]{};zorn26_native_runtime_observation(rt);
            const int appended=snprintf(line+length-2,sizeof(line)-size_t(length-2),
                ",rt=%08x/%08x/%08x/%08x/%08x/%08x/%08x/%08x/%08x/%08x/%08x/%08x/%08x/%08x/%08x/%08x/%08x/%08x/%08x/%08x/%08x/%08x/%08x/%08x\r\n",
                rt[0],rt[1],rt[2],rt[3],rt[4],rt[5],rt[6],rt[7],rt[8],rt[9],rt[10],rt[11],rt[12],rt[13],rt[14],rt[15],rt[16],rt[17],rt[18],rt[19],rt[20],rt[21],rt[22],rt[23]);
            if(appended<0 || size_t(appended)>=sizeof(line)-size_t(length-2))return;
            length+=appended-2;
        }
        if(smr>=83){
            uint32_t ki[32]{};zorn26_native_known_image_observation(ki);
            const int appended=snprintf(line+length-2,sizeof(line)-size_t(length-2),
                ",ki=%08x/%08x/%08x/%08x/%08x/%08x/%08x/%08x/%08x/%08x/%08x/%08x/%08x/%08x/%08x/%08x/%08x/%08x/%08x/%08x/%08x/%08x/%08x/%08x/%08x/%08x/%08x/%08x/%08x/%08x/%08x/%08x\r\n",
                ki[0],ki[1],ki[2],ki[3],ki[4],ki[5],ki[6],ki[7],ki[8],ki[9],ki[10],ki[11],ki[12],ki[13],ki[14],ki[15],ki[16],ki[17],ki[18],ki[19],ki[20],ki[21],ki[22],ki[23],ki[24],ki[25],ki[26],ki[27],ki[28],ki[29],ki[30],ki[31]);
            if(appended<0 || size_t(appended)>=sizeof(line)-size_t(length-2))return;
            length+=appended-2;
        }
        if(smr==85 || smr==86){
            uint32_t kc[40]{};zorn26_native_kernel_client_observation(kc);
            const int appended=snprintf(line+length-2,sizeof(line)-size_t(length-2),
                ",kc=%08x/%08x/%08x/%08x/%08x/%08x/%08x/%08x/%08x/%08x/%08x/%08x/%08x/%08x/%08x/%08x/%08x/%08x/%08x/%08x/%08x/%08x/%08x/%08x/%08x/%08x/%08x/%08x/%08x/%08x/%08x/%08x/%08x/%08x/%08x/%08x/%08x/%08x/%08x/%08x\r\n",
                kc[0],kc[1],kc[2],kc[3],kc[4],kc[5],kc[6],kc[7],kc[8],kc[9],kc[10],kc[11],kc[12],kc[13],kc[14],kc[15],kc[16],kc[17],kc[18],kc[19],kc[20],kc[21],kc[22],kc[23],kc[24],kc[25],kc[26],kc[27],kc[28],kc[29],kc[30],kc[31],kc[32],kc[33],kc[34],kc[35],kc[36],kc[37],kc[38],kc[39]);
            if(appended<0 || size_t(appended)>=sizeof(line)-size_t(length-2))return;
            length+=appended-2;
        }
        if(smr==87 || smr==88){
            const int appended=snprintf(line+length-2,sizeof(line)-size_t(length-2),
                ",ap=%016llx\r\n",static_cast<unsigned long long>(zorn26_native_application_publication()));
            if(appended<0 || size_t(appended)>=sizeof(line)-size_t(length-2))return;
            length+=appended-2;
        }
        if(smr==88){
            char encoded[zorn26_base64_size(sizeof(application.text))+1]{};
            if(application.bytes>=sizeof(application.text))return;
            zorn26_base64_encode(encoded,reinterpret_cast<const uint8_t *>(application.text),application.bytes);
            const int appended=snprintf(line+length-2,sizeof(line)-size_t(length-2),
                ",au=%016llx/%u/%x/%u/%u/%x/%u/%x/%u/%u/%u/%u/%u,at=%s\r\n",
                static_cast<unsigned long long>(application.unique),application.pid,application.flags,
                application.calls,application.method,application.raw,application.closeReturned,application.closeRaw,
                application.attempts,application.copyErrors,application.lines,application.bytes,application.dropped,encoded);
            if(appended<0 || size_t(appended)>=sizeof(line)-size_t(length-2))return;
            length+=appended-2;
            const int traced=snprintf(line+length-2,sizeof(line)-size_t(length-2),
                ",ax=%u/%x/%x/%u/%u/%016llx\r\n",application.prepareStage,application.prepareRaw,
                application.prepareDetail,application.prepareEvents,application.prepareFailed,
                static_cast<unsigned long long>(application.prepareMask));
            if(traced<0 || size_t(traced)>=sizeof(line)-size_t(length-2))return;
            length+=traced-2;
            const int sessions=snprintf(line+length-2,sizeof(line)-size_t(length-2),
                ",ms=%u/%u/%u\r\n",application.sessions,application.sessionRejected,application.reportTerminal);
            if(sessions<0 || size_t(sessions)>=sizeof(line)-size_t(length-2))return;
            length+=sessions-2;
            char rawEncoded[zorn26_base64_size(sizeof(application.rawText))+1]{};
            if(application.rawBytes>=sizeof(application.rawText))return;
            zorn26_base64_encode(rawEncoded,reinterpret_cast<const uint8_t *>(application.rawText),application.rawBytes);
            const int program=snprintf(line+length-2,sizeof(line)-size_t(length-2),
                ",mp=%016llx/%u/%u/%u,mt=%s\r\n",static_cast<unsigned long long>(application.reportUnique),
                application.reportPid,application.rawBytes,application.rawDropped,rawEncoded);
            if(program<0 || size_t(program)>=sizeof(line)-size_t(length-2))return;
            length+=program-2;
            for(unsigned i=0;i<application.sessions && i<4;++i){
                const auto &h=application.history[i];
                const int entry=snprintf(line+length-2,sizeof(line)-size_t(length-2),
                    ",mh%u=%x/%u/%u/%x/%u/%x/%u/%x/%x/%u/%u/%016llx\r\n",
                    i,h.flags,h.calls,h.method,h.raw,h.closeReturned,h.closeRaw,h.prepareStage,h.prepareRaw,
                    h.prepareDetail,h.prepareEvents,h.prepareFailed,static_cast<unsigned long long>(h.prepareMask));
                if(entry<0 || size_t(entry)>=sizeof(line)-size_t(length-2))return;
                length+=entry-2;
            }
        }
        const unsigned tx = zorn26_cdc_run(regs.dwc, line, unsigned(length));
        IOLog("K80 GPU CDC result=%u\n", tx);
    }
}

extern "C" unsigned zorn26_gmu_validate_smr_after_checkpoint();

#include "ZornCdcStream201.h"
#include "ZornProgressFormat202.h"
#include "ZornClientFailureWire261.h"
#include "ZornProgressGate203.h"
extern "C" unsigned zorn26_cdc_stream201(vm_offset_t,ZornCdcNext201,void *);
enum class ZornGpuStartupFailure428 : unsigned {
    BoardStart = 1,
    OwnerPublicationTimeout,
    Checkpoint,
};
struct ZornGpuProgress201 {
    ZornUfsOwner26 *owner;
    unsigned state,result,spawnRaw;
    thread_t worker;
    ZornProgressGate203 gate;
    unsigned emittedPoint; // Sole CDC-consumer ownership.
    // The deferred worker publishes this snapshot with terminal state 5.
    ZornGpuStartupFailure428 startupFailure;
    uint32_t boardStartup[6];
    uint32_t gmuStreams;
    uint64_t gmuContext;
};
static ZornGpuProgress201 zornProgress201{};

extern "C" bool zorn26_wait_persistent_start_gpu(unsigned timeoutMs)
{
    uint64_t deadline = 0;
    clock_interval_to_deadline(timeoutMs, NSEC_PER_MSEC, &deadline);
    do {
        const auto state = __atomic_load_n(&zornProgress201.state, __ATOMIC_ACQUIRE);
        if (state >= 3)
            return state == 3 && __atomic_load_n(&zornProgress201.result, __ATOMIC_RELAXED) == 88;
        if (!timeoutMs || mach_absolute_time() >= deadline)
            return false;
        IOSleep(10);
    } while (true);
}

// One publisher for each immutable sample set; CDC reads only atomic scalars.
static unsigned zornEarlyFlags252,zornCpuDone252,zornCpuMask252,zornCpuOnline252;
static unsigned zornCpuUser252,zornCpuSystem252;
static uint64_t zornEarlyTicks252;
static unsigned zorn_early_mode252(){return zorn_gpu_early_mode252(PE_parse_boot_argn);}
static void zorn_cpu_publish252(unsigned valid,unsigned online,const natural_t (&user)[8],const natural_t (&system)[8]){
 unsigned um=0,sm=0;
 for(unsigned i=0;i<8;++i){if((valid&(1u<<i)) && user[i])um|=1u<<i;if((valid&(1u<<i)) && system[i])sm|=1u<<i;}
 __atomic_store_n(&zornCpuMask252,valid,__ATOMIC_RELAXED);
 __atomic_store_n(&zornCpuOnline252,online,__ATOMIC_RELAXED);
 __atomic_store_n(&zornCpuUser252,um,__ATOMIC_RELAXED);
 __atomic_store_n(&zornCpuSystem252,sm,__ATOMIC_RELAXED);
 __atomic_store_n(&zornCpuDone252,1u,__ATOMIC_RELEASE);
}

#include "ZornTerminalContext231.h"
// Two bounded atomic source censuses only. This is not a global hardware or
// thread-quiescence snapshot;unknown/inconsistent observations remain unknown.
extern "C" unsigned zorn26_gpu_terminal_progress231(void){
    const auto census=[](){
        const unsigned state=__atomic_load_n(&zornProgress201.state,__ATOMIC_ACQUIRE);
        const unsigned requested=__atomic_load_n(&zornProgress201.gate.requested,__ATOMIC_ACQUIRE);
        const unsigned acknowledged=__atomic_load_n(&zornProgress201.gate.acknowledged,__ATOMIC_ACQUIRE);
        const unsigned result=state==3?__atomic_load_n(&zornProgress201.result,__ATOMIC_ACQUIRE):255u;
        return ZornTerminalProgress231{state,requested,acknowledged,result};
    };
    const auto first=census(),second=census();return zorn_terminal_progress_pack231(first,second);
}

// First eligible mapClientMemory64 after completed BoCpuMap13 only.
// The diagnostic call-kind257 is never sent to the native GPU dispatcher.
static unsigned zornCallbackClaimed222,zornCallbackActive222,zornCallbackToken222;
static uintptr_t zornCallbackClient222;
static thread_t zornCallbackThread222;
static ZornProgressGate203 zornCallbackGate222{};
static uint64_t zornCallbackResult222,zornCallbackViewState222,zornCallbackMapState222;
// The existing retained progress owner supplies cadence metadata only.
// Keep both-transfer diagnostic acknowledgements fast before/while a gate waits.
#include "ZornSerialMenu297.h"
#include "ZornIokitDaemonQuiet301.h"
#include <libkern/c++/OSKext.h>
static ZornIokitQuietTracker301 zornIokitQuiet301;
static void zorn26_quiet_iokit_daemon_busy301() {
    auto *serviceRoot = IOService::getServiceRoot();
    if (!serviceRoot || !gIOResourceIOKitKey) return;
    const auto snap = zornIokitQuiet301.applyOnce(
        []() { return OSKext::iokitDaemonAvailable(); },
        [&]() {
            auto userRes = serviceRoot->childFromPath("IOUserResources", gIOServicePlane);
            if (!userRes) return false;
            auto val = userRes->copyProperty(gIOResourceIOKitKey);
            return static_cast<bool>(val);
        },
        [&]() -> uint32_t { return serviceRoot->getBusyState(); },
        [&]() { serviceRoot->adjustBusy(-1); },
        [&]() { IOService::publishUserResource(gIOResourceIOKitKey); });
    IOLog("K80 IOKit quiet301: applied=%u already=%u busy=%u->%u\n",
          snap.applied, snap.alreadyPublished, snap.beforeBusy, snap.afterBusy);
}

extern "C" int zorn26_present_cost_snapshot278(uint32_t (&)[16]);
extern "C" uint32_t zorn26_single_claim_layers548();
extern "C" void zorn26_serial_shot_request265(void);
extern "C" unsigned zorn26_serial_shot_packet265(char *,unsigned,unsigned,const uint8_t (&)[16]);
extern "C" bool zorn26_serial_shot_ready265(void);
#include "ZornManualWire313.h"
extern "C" bool zorn26_ui_menu_done313();
extern "C" bool zorn26_ui_menu_snapshot313(uint32_t (&)[ZornManualWire313::Words]);
extern "C" void zorn26_ui_menu_schedule313(IOService *);
struct ZornUiSceneProvider269 {
    bool ready()const{return zorn26_ui_menu_done313();}
    unsigned packet(char *out,unsigned cap,const uint8_t (&tag)[16])const{
        uint32_t snapshot[ZornManualWire313::Words]{};
        return zorn26_ui_menu_snapshot313(snapshot)?ZornManualWire313::packet(out,cap,snapshot,tag):0;
    }
};
static ZornSerialMux270 zornSerialMux265;
static bool zorn_serial_idle265(void *context){
    if(context!=&zornProgress201)return false;
    const auto &p=zornProgress201;
    return __atomic_load_n(&p.state,__ATOMIC_ACQUIRE)==3 &&
        __atomic_load_n(&p.result,__ATOMIC_ACQUIRE)==88 &&
        __atomic_load_n(&p.gate.requested,__ATOMIC_ACQUIRE)==6 &&
        __atomic_load_n(&p.gate.acknowledged,__ATOMIC_ACQUIRE)==6 &&
        !__atomic_load_n(&p.gate.failed,__ATOMIC_ACQUIRE) &&
        __atomic_load_n(&zornCallbackGate222.requested,__ATOMIC_ACQUIRE)==
            __atomic_load_n(&zornCallbackGate222.acknowledged,__ATOMIC_ACQUIRE) &&
        !__atomic_load_n(&zornCallbackGate222.failed,__ATOMIC_ACQUIRE)?true:false;
}
extern "C" unsigned zorn26_cdc_interval262(void *context){
    if(!zorn_serial_idle265(context))return 3;
    // These slots wait for the display return and immutable screenshot.
    // Poll/send once per second only in the final bounded part of the mux.
    // The transport still requires completion of the preceding transfer.
    if (zornSerialMux265.wire >= 16) return 1;
    if (zornSerialMux265.normal >= 28 && zornSerialMux265.wire < 38) return 1;
    return 1;
}

static unsigned zornCallbackEmitted222; // Sole USB consumer owns this field.
extern "C" int zorn26_gpu_map_gate222(uintptr_t client,unsigned token,unsigned point,uint32_t actualRaw,unsigned resultKnown,unsigned descriptorPresent,unsigned mapState){
 if(!token || token>4096 || point<1 || point>4 || resultKnown>1 || descriptorPresent>1 ||
    (point==1?resultKnown!=0:resultKnown!=1) || (!resultKnown && actualRaw) ||
    (point==1 && descriptorPresent) ||
    (point<3 ? mapState!=0 : point==3 ? (mapState!=1 && mapState!=3) : (mapState!=5 && mapState!=7 && mapState!=15)) ||
    ((mapState&2u) && (actualRaw || !descriptorPresent)))return 0;
 if(point==1){
  if(!zorn26_application_observes_map222(client))return 1;
  unsigned zero=0;
  if(__atomic_compare_exchange_n(&zornCallbackClaimed222,&zero,1,false,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE)){
   zornCallbackClient222=client;zornCallbackThread222=current_thread();
   __atomic_store_n(&zornCallbackToken222,token,__ATOMIC_RELEASE);
   __atomic_store_n(&zornCallbackActive222,1u,__ATOMIC_RELEASE);
  }else {
   if(!__atomic_load_n(&zornCallbackActive222,__ATOMIC_ACQUIRE))return 1;
   if(zornCallbackClient222!=client || zornCallbackThread222!=current_thread() ||
      __atomic_load_n(&zornCallbackToken222,__ATOMIC_ACQUIRE)!=token)return 1;
   return 0;
  }
 }else if(!__atomic_load_n(&zornCallbackActive222,__ATOMIC_ACQUIRE) ||
          zornCallbackClient222!=client || zornCallbackThread222!=current_thread() ||
          __atomic_load_n(&zornCallbackToken222,__ATOMIC_ACQUIRE)!=token)return 1;
 if(__atomic_load_n(&zornCallbackGate222.requested,__ATOMIC_ACQUIRE)+1!=point ||
    __atomic_load_n(&zornCallbackGate222.acknowledged,__ATOMIC_ACQUIRE)+1!=point ||
    __atomic_load_n(&zornCallbackGate222.failed,__ATOMIC_ACQUIRE))return 0;
 __atomic_store_n(&zornCallbackResult222,resultKnown?((uint64_t(point)<<32)|actualRaw):0,__ATOMIC_RELEASE);
 __atomic_store_n(&zornCallbackViewState222,(uint64_t(point)<<32)|descriptorPresent,__ATOMIC_RELEASE);
 __atomic_store_n(&zornCallbackMapState222,(uint64_t(point)<<32)|mapState,__ATOMIC_RELEASE);
 if(!preemption_enabled() || ml_at_interrupt_context() || !ml_get_interrupts_enabled()){
  if(zorn_gate_begin203(zornCallbackGate222,point))__atomic_store_n(&zornCallbackGate222.failed,point,__ATOMIC_RELEASE);return 0;
 }
 __atomic_store_n(&zornCallbackGate222.requested, point, __ATOMIC_RELEASE);
 __atomic_store_n(&zornCallbackGate222.acknowledged, point, __ATOMIC_RELEASE);
 const bool passed = true;
 if(passed && point==4)__atomic_store_n(&zornCallbackActive222,0u,__ATOMIC_RELEASE);
 return passed?1:0;
}

extern "C" bool zorn26_gpu_diagnostic_gate203(unsigned point){
    auto &p=zornProgress201;
    if(!preemption_enabled() || ml_at_interrupt_context() ||
       __atomic_load_n(&p.worker,__ATOMIC_ACQUIRE)!=current_thread() ||
       __atomic_load_n(&p.state,__ATOMIC_ACQUIRE)!=2)return false;
    __atomic_store_n(&p.gate.requested, point, __ATOMIC_RELEASE);
    __atomic_store_n(&p.gate.acknowledged, point, __ATOMIC_RELEASE);
    return true;
}

static bool zornTsensMayStartGpu442();
extern "C" bool zorn26_gmu_deferred_ready252();
extern "C" void zorn26_gpu_board_startup_status428(uint32_t (&)[6]);

extern "C" void zorn26_probe_retained_data(uint32_t (&)[4]);
extern "C" unsigned native_ufs_store_mode();
extern "C" unsigned zorn26_install_retained_personalities();
extern "C" uint32_t zorn26_retained_ramblock_observation(uint64_t *);
extern "C" volatile int native_staged_apps_stage, native_staged_apps_files, native_staged_apps_mib;
extern "C" volatile int native_staged_apps_failed, native_staged_apps_error;
extern "C" int zorn26_session_dir_index, zorn26_session_dir_errno, zorn26_launchd_activation_errno;
extern "C" unsigned zorn26_persistent_start_gpu_observed();
static unsigned retainedCatalogueStage;

extern "C" void zorn26_start_persistent_data_media()
{
    if (native_ufs_store_mode() != 2)
        return;
    const auto stage = zorn26_install_retained_personalities();
    __atomic_store_n(&retainedCatalogueStage, stage, __ATOMIC_RELEASE);
}

static uint32_t retainedDataProbe573[4];
static unsigned retainedDataProbeReady573;

static void zorn_gpu_deferred_worker201(void *cookie, wait_result_t)
{
    auto *p = static_cast<ZornGpuProgress201 *>(cookie);
    __atomic_store_n(&p->worker, current_thread(), __ATOMIC_RELEASE);
    zorn26_probe_retained_data(retainedDataProbe573);
    __atomic_store_n(&retainedDataProbeReady573, 1, __ATOMIC_RELEASE);
    if (native_ufs_store_mode() == 1) {
        // Keep the qualified UFS and CDC bring-up independent of media
        // matching. This worker is already running in thread context.
        __atomic_store_n(&retainedCatalogueStage, 1u, __ATOMIC_RELEASE);
        const auto stage = zorn26_install_retained_personalities();
        __atomic_store_n(&retainedCatalogueStage, stage, __ATOMIC_RELEASE);
    }
    auto failure = ZornGpuStartupFailure428::BoardStart;
    bool completed = false;
    // The CDC callback schedules this worker only after three complete
    // transfers. Do not launch the board from the UFS or USB owner context.
    if (zornTsensMayStartGpu442() && zorn26_gpu_board_platform_start(IOService::getPlatform())) {
        uint64_t deadline = 0;
        clock_interval_to_deadline(30, NSEC_PER_SEC, &deadline);
        const bool ready = zorn_gpu_early_wait252(deadline, zorn26_gmu_deferred_ready252,
            []() { return mach_absolute_time(); }, []() { IOSleep(10); });
        if (ready) {
            failure = ZornGpuStartupFailure428::Checkpoint;
            __atomic_fetch_or(&zornEarlyFlags252, 4u, __ATOMIC_RELEASE);
            __atomic_store_n(&p->state, 2, __ATOMIC_RELEASE);
            if (zorn26_gpu_diagnostic_gate203(1)) {
                const unsigned actual = zorn26_gmu_validate_smr_after_checkpoint();
                __atomic_store_n(&p->result, actual, __ATOMIC_RELAXED);
                __atomic_store_n(&p->state, 3, __ATOMIC_RELEASE);
                completed = true;
            }
        } else {
            failure = ZornGpuStartupFailure428::OwnerPublicationTimeout;
            zorn26_boot_stage328(0xbd);
        }
    } else zorn26_boot_stage328(0xb6);
    if (!completed) {
        p->startupFailure = failure;
        zorn26_gpu_board_startup_status428(p->boardStartup);
        p->gmuStreams = zorn26_gmu_stream_activation_snapshot();
        p->gmuContext = zorn26_gmu_context_irq_snapshot();
        __atomic_store_n(&p->state, 5, __ATOMIC_RELEASE);
    }
    __atomic_store_n(&p->worker, THREAD_NULL, __ATOMIC_RELEASE);
    p->owner->release();
    (void)thread_terminate(current_thread());
    panic("K80 GPU progress worker returned");
}
extern "C" void zorn26_vm_completed_totals264(uint64_t *);
#include "ZornKnownTask266.h"
#include "ZornEarlyDsiTiming381.h"
#include "ZornQueueAdmission397.h"
#include "ZornSustainedScanout400.h"
#include "ZornScanoutSeconds482.h"
#include "ZornLongPresentGap483.h"
#include "ZornScaledStageTrace408.h"
#include "ZornTsensGuard442.h"
#include "ZornEpssCap443.h"
#include "ZornCpuDvfs26.h"
#include "ZornPerfTelemetry26.inc"
#include "ZornSwipeBench26.inc"

extern "C" void houji26_reset_recovery() __attribute__((noreturn));
static uint64_t zornTsensLatest441;
static uint64_t zornTsensCoolUntil442;
namespace Epss443 = ZornEpssCap443;
static unsigned zornEpssStatus443;
static uint64_t zornEpssLatest443;

struct ZornEpssPort443 {
    OSPtr<IOMemoryMap> maps[Epss443::DomainCount]{};

    void map()
    {
        for (unsigned i = 0; i < Epss443::DomainCount; ++i) {
            auto device = IODeviceMemory::withRange(Epss443::Domains[i].base, Epss443::WindowSize);
            if (device) maps[i] = device->map(kIOMapAnywhere | kIOMapInhibitCache);
        }
    }

    bool read(unsigned domain, unsigned offset, uint32_t &value) const
    {
        if (!maps[domain] || (offset & 3) || offset > Epss443::WindowSize - 4) return false;
        value = ml_io_read32(maps[domain]->getVirtualAddress() + offset);
        return true;
    }

    bool write(unsigned domain, unsigned offset, uint32_t value) const
    {
        if (!maps[domain] || (offset & 3) || offset < Epss443::PerfRequest ||
            offset > Epss443::VoteRegister(Epss443::Domains[domain].cores - 1) ||
            value >= Epss443::Domains[domain].rows) return false;
        ml_io_write32(maps[domain]->getVirtualAddress() + offset, value);
        __asm__ volatile("dsb sy" ::: "memory");
        return true;
    }
};
static bool zornTsensMayStartGpu442()
{
    if (__atomic_load_n(&zornEpssStatus443, __ATOMIC_ACQUIRE) != unsigned(Epss443::Status::Verified))
        return false;
    const auto until = __atomic_load_n(&zornTsensCoolUntil442, __ATOMIC_ACQUIRE);
    return ZornTsensGuard442::fresh(until, mach_absolute_time());
}

static uint64_t zornTsensTimeUS441()
{
    uint64_t nanoseconds = 0;
    absolutetime_to_nanoseconds(mach_absolute_time(), &nanoseconds);
    return nanoseconds / 1000;
}

static void zornTsensWorker441(void *, wait_result_t)
{
    thread_set_thread_name(current_thread(), "zorn-tsens");
    namespace Tsens = ZornTsens441;
    namespace Guard = ZornTsensGuard442;
    Guard::Policy policy{};
    ZornEpssPort443 epss{};
    Epss443::Plan cap{};
    auto capStatus = Epss443::Status::Pending;
    OSPtr<IOMemoryMap> maps[sizeof(Tsens::Banks) / sizeof(Tsens::Banks[0])]{};
    for (unsigned i = 0; i < sizeof(maps) / sizeof(maps[0]); ++i) {
        auto memory = IODeviceMemory::withRange(Tsens::Banks[i].address, Tsens::MappingBytes);
        if (!memory) continue;
        maps[i] = memory->map(kIOMapAnywhere | kIOMapInhibitCache | kIOMapReadOnly);
    }
    for (unsigned sequence = 1;; ++sequence) {
        const auto observed = Tsens::sample([&](unsigned bank, unsigned offset) {
            if (!maps[bank]) return 0u;
            return ml_io_read32(maps[bank]->getVirtualAddress() + offset);
        },
            zornTsensTimeUS441, [] { IOSleep(1); });
        __atomic_store_n(&zornTsensLatest441, observed.pack(sequence), __ATOMIC_RELEASE);
        zorn26_tsens_publish(observed.cpu.hottest, observed.gpu.hottest,
            (observed.cpu.count > 0 && observed.gpu.count > 0) ? 1u : 0u);
        uint64_t expires = 0;
        clock_interval_to_deadline(Guard::SensorTimeoutMS, NSEC_PER_MSEC, &expires);
        const auto stop = policy.observe(observed, mach_absolute_time(), expires,
            __atomic_load_n(&zornProgress201.state, __ATOMIC_ACQUIRE) != 0);
        __atomic_store_n(&zornTsensCoolUntil442, policy.coolUntil, __ATOMIC_RELEASE);
        if (stop != Guard::Stop::None) {
            IOLog("K80 TSENS stop %u: cpu=%d/%u gpu=%d/%u deciC; returning to Recovery\n",
                unsigned(stop), observed.cpu.hottest, observed.cpu.count,
                observed.gpu.hottest, observed.gpu.count);
            houji26_reset_recovery();
        }
        uint64_t readback = 0;
        static bool zorn26CpuDvfsActive = false;
        if (capStatus == Epss443::Status::Pending && policy.coolUntil) {
            if (ZornCpuDvfs26::startIfEnabled(readback)) {
                zorn26CpuDvfsActive = true;
                capStatus = Epss443::Status::Verified;
            } else {
                epss.map();
                capStatus = Epss443::lower(epss, cap, readback);
            }
        } else if (capStatus == Epss443::Status::Verified) {
            if (zorn26CpuDvfsActive) {
                readback = ZornCpuDvfs26::packObserved();
            } else if (!Epss443::observe(epss, cap, readback)) {
                capStatus = Epss443::Status::RequestChanged;
            }
        }
        if (capStatus == Epss443::Status::Verified) {
            __atomic_store_n(&zornEpssLatest443, readback, __ATOMIC_RELAXED);
            if (zornProgress201.owner && zornTsensMayStartGpu442()) {
                unsigned zeroState = 0;
                if (__atomic_compare_exchange_n(&zornProgress201.state, &zeroState, 1u, false, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) {
                    zornProgress201.owner->retain();
                    thread_t gpuWorker = THREAD_NULL;
                    const auto gkr = kernel_thread_start(zorn_gpu_deferred_worker201, &zornProgress201, &gpuWorker);
                    __atomic_store_n(&zornProgress201.spawnRaw, unsigned(gkr), __ATOMIC_RELEASE);
                    if (gkr == KERN_SUCCESS && gpuWorker != THREAD_NULL) thread_deallocate(gpuWorker);
                    else if (gkr != KERN_SUCCESS) { zornProgress201.owner->release(); __atomic_store_n(&zornProgress201.state, 4u, __ATOMIC_RELEASE); }
                }
            }
        }
        __atomic_store_n(&zornEpssStatus443, unsigned(capStatus), __ATOMIC_RELEASE);
        if (capStatus == Epss443::Status::Uncertain || capStatus == Epss443::Status::RequestChanged) {
            IOLog("K80 EPSS cap readback stopped: status=%u; returning to Recovery\n", unsigned(capStatus));
            houji26_reset_recovery();
        }
        IOSleep(Tsens::SamplePeriodMS);
    }
}
extern "C" bool zorn26_scanout_loss_snapshot431(uint32_t (&)[7]);
#include "ZornScreenProbeLaunch448.h"
#include "ZornVigMediaGeometry.h"
#include "ZornQseedRoundTrip.h"
#include "ZornQseedTrace477.h"
#include "ZornPostAutoRefresh479.h"
extern "C" uint32_t zorn26_snapshot_retired563();
extern "C" bool zorn26_snapshot_release565(uint32_t (&)[3]);
extern "C" bool zorn26_snapshot_matched561(uint32_t (&)[8]);
extern "C" bool zorn26_snapshot_frame555(uint32_t (&)[10]);
extern "C" bool zorn26_snapshot_native_scan535(uint32_t (&)[10]);
extern "C" bool zorn26_auto_cadence_snapshot524(uint32_t (&)[12]);
extern "C" bool zorn26_two_te_live_snapshot510(uint32_t (&)[8]);
extern "C" bool zorn26_two_te_fault_snapshot512(uint32_t (&)[10]);
extern "C" bool zorn26_post_refresh_snapshot479(uint32_t (&)[ZornPostAutoRefresh479::Words]);
extern "C" bool zorn26_qseed_trace477(uint32_t (&)[ZornQseedTrace477::Words]);
extern "C" bool zorn26_qseed_snapshot476(uint32_t (&)[ZornQseedRoundTrip::Words]);
extern "C" bool zorn26_vig_geometry_snapshot475(uint32_t (&)[ZornVigMediaGeometry::Words]);
extern "C" uint32_t zorn26_root_overlay_stage447();
extern "C" bool zorn26_scaled_stage_snapshot408(ZornScaledStageTrace408::Summary &);
extern "C" bool zorn26_dsi_busy_snapshot498(uint32_t (&)[11]);
extern "C" bool zorn26_sustained_scanout_snapshot400(ZornSustainedScanout400::Summary &);
extern "C" bool zorn26_sampled_scanout_snapshot453(uint32_t (&)[5]);
extern "C" bool zorn26_scanout_seconds482(ZornScanoutSeconds482::Trace &);
extern "C" bool zorn26_long_present_gap483(ZornLongPresentGap483::Trace &);
extern "C" bool zorn26_overlay_cutover501(uint32_t (&)[3]);
extern "C" bool zorn26_queue_admission_snapshot397(ZornQueueAdmission397::Trace &);
extern "C" bool zorn26_early_dsi_snapshot381(uint32_t (&)[ZornEarlyDsiTiming381::Words]);
extern "C" void zorn26_touch_smmu_report363(uint32_t *);
// The sole CDC consumer keeps two real presenter snapshots. Collect after
// native RGB sampling and send in unused space, including the final row.
extern "C" void zorn26_present_wait_counts550(uint32_t (&)[6]);
extern "C" uint32_t zorn26_extra_retirements551(void);
extern "C" void zorn26_present_retry_us552(uint32_t (&)[5]);
extern "C" void zorn26_pending_observations553(uint32_t (&)[6]);
extern "C" void zorn26_producer_observations554(uint32_t (&)[8]);
extern "C" uint64_t zorn26_map_times559();
struct OrdinaryCostWindow549 {
    uint32_t mapSamples[2][4]{};
    uint32_t producerObservations[2][8]{};
    uint32_t observations[2][6]{};
    uint32_t retryUs[2][5]{};
    uint32_t extraRetired[2]{};
    uint32_t waits[2][6]{};
    uint32_t rows[2][16]{};
    unsigned count = 0;
    void observe(uint32_t rgbEndUs) {
        if (count == 2) return;
        uint32_t current[16]{};
        if (!zorn26_present_cost_snapshot278(current) || current[0] != 278 ||
            current[14] || uint64_t(current[2])*1000 < rgbEndUs) return;
        if (count && (current[2] < rows[0][2] ||
            current[2] - rows[0][2] < 8000 || current[1] <= rows[0][1])) return;
        mapSamples[count][0] = uint32_t(zornTsensTimeUS441());
        const uint64_t mapTimes = zorn26_map_times559();
        mapSamples[count][1] = uint32_t(zornTsensTimeUS441());
        mapSamples[count][2] = uint32_t(mapTimes >> 32);
        mapSamples[count][3] = uint32_t(mapTimes);
        zorn26_present_wait_counts550(waits[count]);
        zorn26_producer_observations554(producerObservations[count]);
        zorn26_pending_observations553(observations[count]);
        zorn26_present_retry_us552(retryUs[count]);
        extraRetired[count] = zorn26_extra_retirements551();
        memcpy(rows[count++], current, sizeof(current));
    }
};
static OrdinaryCostWindow549 ordinaryCost549;

static unsigned zorn_gpu_progress_next201(void *cookie,char *line,unsigned cap,unsigned completedFrames){
    auto *p=static_cast<ZornGpuProgress201 *>(cookie);
    // Callback receives only actual complete transfers. Never acknowledge a
    // newly sampled point until the frame carrying it has itself completed.
    if(completedFrames){
        (void)zorn_gate_ack203(p->gate,p->emittedPoint);
        (void)zorn_gate_ack203(zornCallbackGate222,zornCallbackEmitted222);
    }
    // Three actual pre-GPU frames prove repeated transport, including >3s idle.
    // The diagnostic gate supplies no native hardware/client authority.
    unsigned zeroStateCdc = 0;
    if (completedFrames>=3 && zornTsensMayStartGpu442() && __atomic_compare_exchange_n(&p->state,&zeroStateCdc,1u,false,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE)){
        p->owner->retain();
        thread_t worker=THREAD_NULL;
        const auto kr=kernel_thread_start(zorn_gpu_deferred_worker201,p,&worker);
        __atomic_store_n(&p->spawnRaw,unsigned(kr),__ATOMIC_RELEASE);
        if(kr==KERN_SUCCESS && worker!=THREAD_NULL)thread_deallocate(worker);
        else if(kr!=KERN_SUCCESS){p->owner->release();__atomic_store_n(&p->state,4,__ATOMIC_RELEASE);}
        // Success without a handle is unexpected: retain, never restart/release.
    }
    ZornApplicationObservation26 observation{};
    const unsigned got=zorn26_application_snapshot(&observation)?1u:0u;
    const unsigned state=__atomic_load_n(&p->state,__ATOMIC_ACQUIRE);
    const unsigned result=state==3?__atomic_load_n(&p->result,__ATOMIC_RELAXED):0;
    const unsigned point=__atomic_load_n(&p->gate.requested,__ATOMIC_ACQUIRE);
    const unsigned ack=__atomic_load_n(&p->gate.acknowledged,__ATOMIC_ACQUIRE);
    const unsigned failed=__atomic_load_n(&p->gate.failed,__ATOMIC_ACQUIRE);
    const unsigned callbackPoint=__atomic_load_n(&zornCallbackGate222.requested,__ATOMIC_ACQUIRE);
    unsigned size=zorn_progress_format202(line,cap,"beb8462c4ca545faace869cf8996bca2",completedFrames,state,result,
        __atomic_load_n(&p->spawnRaw,__ATOMIC_ACQUIRE),got,zorn26_native_application_publication(),observation,
        point,ack,failed,
        callbackPoint,
        __atomic_load_n(&zornCallbackGate222.acknowledged,__ATOMIC_ACQUIRE),
        __atomic_load_n(&zornCallbackGate222.failed,__ATOMIC_ACQUIRE),
        __atomic_load_n(&zornCallbackResult222,__ATOMIC_ACQUIRE),
        callbackPoint?257u:0u,
        callbackPoint?__atomic_load_n(&zornCallbackToken222,__ATOMIC_ACQUIRE):0u,
        __atomic_load_n(&zornCallbackViewState222,__ATOMIC_ACQUIRE),
        __atomic_load_n(&zornCallbackMapState222,__ATOMIC_ACQUIRE));
    if(size>=2){
        uint32_t dp[16]{};const unsigned available=zorn26_present_snapshot245(dp)?1u:0u;
        const int n=snprintf(line+size-2,cap-(size-2),
            ",dp=%u/%08x/%08x/%08x/%08x/%08x/%08x/%08x/%08x/%08x/%08x/%08x/%08x/%08x/%08x/%08x/%08x\r\n",
            available,dp[0],dp[1],dp[2],dp[3],dp[4],dp[5],dp[6],dp[7],dp[8],dp[9],dp[10],dp[11],dp[12],dp[13],dp[14],dp[15]);
        if(n<0 || unsigned(n)>=cap-(size-2))return 0;
        size+=unsigned(n)-2;
    }
    if(size>=2){
        uint32_t kp[16]{};const unsigned available=zorn26_known_present_snapshot247(kp)?1u:0u;
        const int n=snprintf(line+size-2,cap-(size-2),
            ",kp=%u/%08x/%08x/%08x/%08x/%08x/%08x/%08x/%08x/%08x/%08x/%08x/%08x/%08x/%08x/%08x/%08x\r\n",
            available,kp[0],kp[1],kp[2],kp[3],kp[4],kp[5],kp[6],kp[7],kp[8],kp[9],kp[10],kp[11],kp[12],kp[13],kp[14],kp[15]);
        if(n<0 || unsigned(n)>=cap-(size-2))return 0;
        size+=unsigned(n)-2;
    }
    if(size>=2 && zorn_early_mode252()==1){
        const unsigned done=__atomic_load_n(&zornCpuDone252,__ATOMIC_ACQUIRE);
        const int n=snprintf(line+size-2,cap-(size-2),",ep=%x/%llx/%u/%x/%u/%x/%x\r\n",
            __atomic_load_n(&zornEarlyFlags252,__ATOMIC_ACQUIRE),
            static_cast<unsigned long long>(__atomic_load_n(&zornEarlyTicks252,__ATOMIC_ACQUIRE)),done,
            done?__atomic_load_n(&zornCpuMask252,__ATOMIC_RELAXED):0u,
            done?__atomic_load_n(&zornCpuOnline252,__ATOMIC_RELAXED):0u,
            done?__atomic_load_n(&zornCpuUser252,__ATOMIC_RELAXED):0u,
            done?__atomic_load_n(&zornCpuSystem252,__ATOMIC_RELAXED):0u);
        if(n<0 || unsigned(n)>=cap-(size-2))return 0;size+=unsigned(n)-2;
    }
    ZornClientFailure261 failure261{};
    const unsigned haveFailure261=zorn_failure_snapshot261(completedFrames,&failure261)?1u:0u;
    size=zorn_failure_append261(line,cap,size,haveFailure261,failure261);
    // Completed startup publishes the actual Domain runtime-capacity observation.
    // Read only after the worker's release/acquire completion;no hardware access.
    unsigned runtime263[24]{};
    if(state==3 && result==88)zorn26_native_runtime_observation(runtime263);
    if(size<2 || size>=cap)return 0;
    const int capacityBytes263=snprintf(line+size-2,cap-(size-2),",rc=%08x\r\n",runtime263[11]);
    if(capacityBytes263<0 || unsigned(capacityBytes263)>=cap-(size-2))return 0;
    size+=unsigned(capacityBytes263)-2;
    // Independently sampled cumulative successful VM transactions,not a live
    // range census or leak verdict;the existing backend is the sole producer.
    uint64_t vm264[4]{};zorn26_vm_completed_totals264(vm264);
    const int vmBytes264=snprintf(line+size-2,cap-(size-2),",vm=%016llx/%016llx/%016llx/%016llx\r\n",
        (unsigned long long)vm264[0],(unsigned long long)vm264[1],(unsigned long long)vm264[2],(unsigned long long)vm264[3]);
    if(vmBytes264<0 || unsigned(vmBytes264)>=cap-(size-2))return 0;
    size+=unsigned(vmBytes264)-2;
    // The retained worker publishes all original task-result stores before
    // state3. Until then zero means unavailable,never successful hardware.
    uint32_t known266[32]{};const unsigned knownAvailable266=state==3?1u:0u;
    if(knownAvailable266)zorn26_native_known_image_observation(known266);
    size=zorn_known_task_append266(line,cap,size,knownAvailable266,known266);
    if(!size)return 0;
    if (__atomic_load_n(&retainedDataProbeReady573, __ATOMIC_ACQUIRE)) {
        char data[48];
        const int bytes = snprintf(data, sizeof(data), ",ds573=%08x/%08x/%08x/%08x",
            retainedDataProbe573[0], retainedDataProbe573[1], retainedDataProbe573[2], retainedDataProbe573[3]);
        if (bytes > 0 && unsigned(bytes) < sizeof(data))
            size = ZornQueueAdmission397::append(line, cap, size, data, unsigned(bytes));
    }
    uint64_t retainedReads = 0;
    const uint32_t retainedReady = zorn26_retained_ramblock_observation(&retainedReads);
    char retainedBlock[28];
    const int retainedBytes = snprintf(retainedBlock, sizeof(retainedBlock), ",rb574=%u/%llx",
        retainedReady, static_cast<unsigned long long>(retainedReads));
    if (retainedBytes > 0 && unsigned(retainedBytes) < sizeof(retainedBlock))
        size = ZornQueueAdmission397::append(line, cap, size, retainedBlock, unsigned(retainedBytes));
    char catalogue[19];
    const int catalogueBytes = snprintf(catalogue, sizeof(catalogue), ",rbc=%u",
        __atomic_load_n(&retainedCatalogueStage, __ATOMIC_ACQUIRE));
    if (catalogueBytes > 0 && unsigned(catalogueBytes) < sizeof(catalogue))
        size = ZornQueueAdmission397::append(line, cap, size, catalogue, unsigned(catalogueBytes));

    {
        char staging[96];
        const int bytes = snprintf(staging, sizeof(staging), ",nstg=%d/%d/%d/%d/%d",
            native_staged_apps_stage, native_staged_apps_files, native_staged_apps_mib,
            native_staged_apps_failed, native_staged_apps_error);
        if (bytes > 0 && unsigned(bytes) < sizeof(staging))
            size = ZornQueueAdmission397::append(line, cap, size, staging, unsigned(bytes));
    }
    {
        char btn[96];
        const int bytes = snprintf(btn, sizeof(btn), ",btn26=%d/%d/%d/%x/%d/%d/%d/%x/%d/%d",
            (int)zorn_buttons_stats[0], (int)zorn_buttons_stats[1], (int)zorn_buttons_stats[2],
            (unsigned)zorn_buttons_stats[3], (int)zorn_buttons_stats[4], (int)zorn_buttons_stats[5],
            (int)zorn_buttons_stats[6], (unsigned)zorn_buttons_stats[7], (int)zorn_buttons_stats[8],
            (int)zorn_buttons_stats[9]);
        if (bytes > 0 && unsigned(bytes) < sizeof(btn))
            size = ZornQueueAdmission397::append(line, cap, size, btn, unsigned(bytes));
    }
    {
        char delay[22];
        const int bytes = snprintf(delay, sizeof(delay), ",rgate=%u", zorn26_persistent_start_gpu_observed());
        if (bytes > 0 && unsigned(bytes) < sizeof(delay))
            size = ZornQueueAdmission397::append(line, cap, size, delay, unsigned(bytes));
    }
    char thermal[26];
    const auto packed = __atomic_load_n(&zornTsensLatest441, __ATOMIC_ACQUIRE);
    const int thermalBytes = snprintf(thermal, sizeof(thermal), ",th441=%016llx",
        static_cast<unsigned long long>(packed));
    if (thermalBytes > 0 && unsigned(thermalBytes) < sizeof(thermal))
        size = ZornQueueAdmission397::append(line, cap, size, thermal, unsigned(thermalBytes));
    char epss[30];
    const unsigned epssStatus = __atomic_load_n(&zornEpssStatus443, __ATOMIC_ACQUIRE);
    const auto epssValue = __atomic_load_n(&zornEpssLatest443, __ATOMIC_RELAXED);
    const int epssBytes = snprintf(epss, sizeof(epss), ",ep443=%x/%016llx", epssStatus,
        epssStatus == unsigned(Epss443::Status::Verified) ? static_cast<unsigned long long>(epssValue) : 0ull);
    if (epssBytes > 0 && unsigned(epssBytes) < sizeof(epss))
        size = ZornQueueAdmission397::append(line, cap, size, epss, unsigned(epssBytes));
    char rootOverlay[12];
    const int overlayBytes = snprintf(rootOverlay, sizeof(rootOverlay), ",ro447=%x", zorn26_root_overlay_stage447());
    if (overlayBytes > 0 && unsigned(overlayBytes) < sizeof(rootOverlay))
        size = ZornQueueAdmission397::append(line, cap, size, rootOverlay, unsigned(overlayBytes));
    unsigned opener = 0, application = 0, result448 = 0;
    zorn26_screen_probe_snapshot448(&opener, &application, &result448);
    char launcher[32];
    const int launcherBytes = snprintf(launcher, sizeof(launcher), ",sp449=%x/%x/%x/%x",
        opener, application, result448, zorn26_screen_display_stage449());
    if (launcherBytes > 0 && unsigned(launcherBytes) < sizeof(launcher))
        size = ZornQueueAdmission397::append(line, cap, size, launcher, unsigned(launcherBytes));
    if (result448 == 36 || result448 == 37) {
        ZornScreenError468 detail{};
        if (zorn26_screen_probe_error_snapshot468(&detail)) {
            char summary[ZornScreenErrorBytes468 + sizeof(",fbr468=")];
            const int n = snprintf(summary, sizeof(summary), ",fbr468=%s", detail.text);
            if (n > 0 && unsigned(n) < sizeof(summary))
                size = ZornQueueAdmission397::append(line, cap, size, summary, unsigned(n));
        }
    }
    if (state == 5) {
        char summary[112];
        const auto &board = p->boardStartup;
        const int n = snprintf(summary, sizeof(summary),
            ",gs428=%x/%02x/%08x/%08x/%08x/%08x/%08x/%08x/%016llx",
            unsigned(p->startupFailure), board[0], board[1], board[2], board[3], board[4],
            board[5], p->gmuStreams, static_cast<unsigned long long>(p->gmuContext));
        if (n > 0 && unsigned(n) < sizeof(summary))
            size = ZornQueueAdmission397::append(line, cap, size, summary, unsigned(n));
    }
    uint32_t qseed[ZornQseedRoundTrip::Words]{};
    const bool qseedAvailable = zorn26_qseed_snapshot476(qseed);
    if (qseedAvailable) {
        char payload[64];
        const int count = snprintf(payload, sizeof(payload), ",qs476=%x/%x/%x/%x/%x/%x",
            qseed[0], qseed[1], qseed[2], qseed[3], qseed[4], qseed[5]);
        if (count > 0 && unsigned(count) < sizeof(payload))
            size = ZornQueueAdmission397::append(line, cap, size, payload, unsigned(count));
    }
    uint32_t qseedDetail[ZornQseedTrace477::Words]{};
    if (qseedAvailable && zorn26_qseed_trace477(qseedDetail)) {
        char payload[72];
        const int count = snprintf(payload, sizeof(payload), ",qd477=%x/%x/%x/%x/%x/%x/%x",
            qseedDetail[0], qseedDetail[1], qseedDetail[2], qseedDetail[3],
            qseedDetail[4], qseedDetail[5], qseedDetail[6]);
        if (count > 0 && unsigned(count) < sizeof(payload))
            size = ZornQueueAdmission397::append(line, cap, size, payload, unsigned(count));
    }
    uint32_t post[ZornPostAutoRefresh479::Words]{};
    if (zorn26_post_refresh_snapshot479(post)) {
        char payload[128];
        const int count = snprintf(payload, sizeof(payload), ",au521=%x/%x/%x/%x/%x/%x/%x,af500=%x/%x/%x/%x/%x",
            ZornSustainedScanout400::DurationUs, post[0], post[1], post[2], post[3], post[4], post[5],
            post[1], post[2], post[6], post[7], post[8]);
        if (count > 0 && unsigned(count) < sizeof(payload))
            size = ZornQueueAdmission397::append(line, cap, size, payload, unsigned(count));
    }
    uint32_t twoTe510[8]{};
    if (zorn26_two_te_live_snapshot510(twoTe510)) {
        char payload[88];
        const int count = snprintf(payload, sizeof(payload), ",tl521=%x/%x/%x/%x/%x/%x/%x/%x",
            twoTe510[0], twoTe510[1], twoTe510[2], twoTe510[3],
            twoTe510[4], twoTe510[5], twoTe510[6], twoTe510[7]);
        if (count > 0 && unsigned(count) < sizeof(payload))
            size = ZornQueueAdmission397::append(line, cap, size, payload, unsigned(count));
    }
    uint32_t fault512[10]{};
    if (zorn26_two_te_fault_snapshot512(fault512)) {
        char payload[104];
        const int count = snprintf(payload, sizeof(payload), ",tf521=%x/%x/%x/%x/%x/%x/%x/%x/%x/%x",
            fault512[0], fault512[1], fault512[2], fault512[3], fault512[4], fault512[5],
            fault512[6], fault512[7], fault512[8], fault512[9]);
        if (count > 0 && unsigned(count) < sizeof(payload))
            size = ZornQueueAdmission397::append(line, cap, size, payload, unsigned(count));
    }
    uint32_t cadence508[12]{};
    if (zorn26_auto_cadence_snapshot524(cadence508)) {
        char payload[128];
        // With immediate native admission only the fast interval was sampled.
        // The independent post-restore observation remains in au521.
        int count;
        if (cadence508[0]) {
            count = snprintf(payload, sizeof(payload), ",ar526=%x/%x/%x/%x/%x/%x/%x/%x,cp524=%x/%x/%x/%x",
                cadence508[0], cadence508[1], cadence508[2], cadence508[3],
                cadence508[4], cadence508[5], cadence508[6], cadence508[7],
                cadence508[8], cadence508[9], cadence508[10], cadence508[11]);
        } else {
            count = snprintf(payload, sizeof(payload), ",af543=%x/%x/%x/%x/%x/%x/%x/%x",
                cadence508[1], cadence508[2],
                cadence508[4], cadence508[5], cadence508[6], cadence508[7],
                cadence508[10], cadence508[11]);
        }
        if (count > 0 && unsigned(count) < sizeof(payload))
            size = ZornQueueAdmission397::append(line, cap, size, payload, unsigned(count));
    }
    uint32_t cutover[3]{};
    if (zorn26_overlay_cutover501(cutover)) {
        char payload[40];
        const int count = snprintf(payload, sizeof(payload), ",ov521=%x/%x/%x",
                                   cutover[0], cutover[1], cutover[2]);
        if (count > 0 && unsigned(count) < sizeof(payload))
            size = ZornQueueAdmission397::append(line, cap, size, payload, unsigned(count));
    }
    static uint32_t journalCursor248=0;
    uint32_t touch[7]{};
    zorn26_touch_smmu_report363(touch);
    namespace Display = ZornEarlyDsiTiming381;
    uint32_t display[Display::Words]{};
    char displaySummary[Display::MaxBytes + 1];
    // The QSEED transaction precedes the legacy reporting window. An abort
    // here cannot be encoded as a started legacy transfer.
    const bool legacyWindow = !qseedAvailable || qseed[ZornQseedRoundTrip::Status] == ZornQseedRoundTrip::Restored;
    const unsigned displayBytes = legacyWindow && zorn26_early_dsi_snapshot381(display) ?
        Display::format(displaySummary, display, zorn26_base64_encode) : 0;
    char touchSummary[72];
    unsigned touchBytes = 0;
    if (touch[0]) {
        const int count = snprintf(touchSummary, sizeof(touchSummary), ",ts371=%08x/%08x/%08x/%08x/%08x/%08x/%08x",
                                  touch[0], touch[1], touch[2], touch[3], touch[4], touch[5], touch[6]);
        if (count > 0 && unsigned(count) < sizeof(touchSummary)) touchBytes = unsigned(count);
    }
    namespace Queue = ZornQueueAdmission397;
    char sustainedSummary[100], stageSummary[160], lossSummary[75], rgbSummary[54], timingSummary[128], gapSummary[95];
    unsigned sustainedBytes = 0, stageBytes = 0, lossBytes = 0, rgbBytes = 0, timingBytes = 0, gapBytes = 0;
    static_assert(ZornScanoutSeconds482::Seconds ==
                  (ZornSustainedScanout400::DurationUs + ZornSustainedScanout400::MaxTailUs) / ZornScanoutSeconds482::SecondUs + 1);
    constexpr char cadencePrefix[] = ",pc523=";
    constexpr unsigned prefixBytes = sizeof(cadencePrefix) - 1;
    char cadenceSummary[prefixBytes + ((2 * ZornScanoutSeconds482::Seconds + 2) / 3) * 4 + 1];
    unsigned cadenceBytes = 0;
    constexpr char gapPrefix[] = ",lg483=";
    constexpr unsigned gapPrefixBytes = sizeof(gapPrefix) - 1;
    constexpr unsigned gapWireBytes = sizeof(ZornLongPresentGap483::Trace);
    char longGapSummary[gapPrefixBytes + ((gapWireBytes + 2) / 3) * 4 + 1];
    unsigned longGapBytes = 0;
    char linkSummary[64];
    unsigned linkBytes = 0;
    char busySummary[128];
    unsigned busyBytes = 0;
    ZornSustainedScanout400::Summary sustained{};
    if (size && zorn26_sustained_scanout_snapshot400(sustained)) {
        const int n = snprintf(sustainedSummary, sizeof(sustainedSummary), ",ls521=%x/%x/%x/%x/%x/%x/%x/%x/%x/%x",
            sustained.startUs, sustained.stopUs, sustained.firstDoneUs, sustained.lastDoneUs,
            sustained.attempts, sustained.completed, sustained.refused, sustained.lastTransfer,
            sustained.result, sustained.retain);
        if (n > 0 && unsigned(n) < sizeof(sustainedSummary))
            sustainedBytes = unsigned(n);

        const auto &link = sustained.link;
        if (sustainedBytes && !sustained.retain && !link.invalid && link.count && link.count == sustained.completed) {
            const int length = snprintf(linkSummary, sizeof(linkSummary), ",dl493=%x/%x/%x/%x/%x/%x",
                sustained.startUs, link.count, link.latchUs, link.ctlUs, link.dsiUs, link.afterDsiUs);
            if (length > 0 && unsigned(length) < sizeof(linkSummary))
                linkBytes = unsigned(length);
        }

        uint32_t busy[11]{};
        if (linkBytes && zorn26_dsi_busy_snapshot498(busy) &&
            busy[0] == sustained.startUs && busy[1] == sustained.completed) {
            const int length = snprintf(busySummary, sizeof(busySummary), ",db498=%x/%x/%x/%x/%x/%x,te499=%x/%x/%x/%x/%x",
                busy[0], busy[1], busy[2], busy[3], busy[4], busy[5],
                busy[6], busy[7], busy[8], busy[9], busy[10]);
            if (length > 0 && unsigned(length) < sizeof(busySummary))
                busyBytes = unsigned(length);
        }

        uint32_t rgb[5]{};
        if (sustainedBytes && zorn26_sampled_scanout_snapshot453(rgb) &&
            rgb[0] == sustained.startUs && rgb[1] == sustained.completed) {
            const int count = snprintf(rgbSummary, sizeof(rgbSummary), ",rgb453=%x/%x/%x/%x/%x",
                rgb[0], rgb[1], rgb[2], rgb[3], rgb[4]);
            if (count > 0 && unsigned(count) < sizeof(rgbSummary))
                rgbBytes = unsigned(count);
            ZornScanoutSeconds482::Trace seconds{};
            if (rgbBytes && zorn26_scanout_seconds482(seconds)) {
                unsigned completed = 0, changed = 0;
                for (const auto &bin : seconds.bins) {
                    completed += bin.completed;
                    changed += bin.changed;
                }
                if (completed == rgb[1] && changed == rgb[2]) {
                    memcpy(cadenceSummary, cadencePrefix, prefixBytes);
                    zorn26_base64_encode(cadenceSummary + prefixBytes,
                        reinterpret_cast<const uint8_t *>(seconds.bins), sizeof(seconds.bins));
                    cadenceBytes = sizeof(cadenceSummary) - 1;
                }
            }
        }

        ZornScaledStageTrace408::Summary stage{};
        if (sustainedBytes && zorn26_scaled_stage_snapshot408(stage) && stage.startUs == sustained.startUs) {
            const int count = snprintf(stageSummary, sizeof(stageSummary), ",st408=%x/%x/%x/%x/%x/%llx/%llx/%llx/%llx/%llx",
                stage.startUs, stage.requested, stage.capacity, stage.copied, stage.stagedCompleted,
                stage.bytes, stage.copyUs, stage.maxCopyUs, stage.stagedDrawUs, stage.directDrawUs);
            if (count > 0 && unsigned(count) < sizeof(stageSummary))
                stageBytes = unsigned(count);
            const auto &gap = stage.gapTiming;
            if (!gap.invalid && gap.count && gap.count + 1 == sustained.completed) {
                const int length = snprintf(gapSummary, sizeof(gapSummary), ",pg470=%x/%x/%x/%x/%x/%x/%x/%x",
                    stage.startUs, gap.count, gap.totalUs, gap.maxUs,
                    gap.partUs[ZornScaledStageTrace408::QueueSleep], gap.partUs[ZornScaledStageTrace408::GpuProgressSleep],
                    gap.partUs[ZornScaledStageTrace408::WriterProgressSleep], gap.partUs[ZornScaledStageTrace408::ClearKept]);
                if (length > 0 && unsigned(length) < sizeof(gapSummary))
                    gapBytes = unsigned(length);
                ZornLongPresentGap483::Trace stalls{};
                static_assert(__BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__);
                if (gapBytes && zorn26_long_present_gap483(stalls)) {
                    memcpy(longGapSummary, gapPrefix, gapPrefixBytes);
                    zorn26_base64_encode(longGapSummary + gapPrefixBytes,
                        reinterpret_cast<const uint8_t *>(stalls.longest), sizeof(stalls.longest));
                    longGapBytes = sizeof(longGapSummary) - 1;
                }
            }
            const auto &timing = stage.transferTiming;
            if (timing.count && timing.count == sustained.completed) {
                const int length = snprintf(timingSummary, sizeof(timingSummary),
                    ",tm462=%x/%x/%llx/%llx/%llx/%llx/%llx/%llx",
                    stage.startUs, timing.count, timing.queueToDrawUs, timing.readyToProgramUs,
                    timing.programToDoneUs, timing.maxQueueToDrawUs, timing.maxReadyToProgramUs,
                    timing.maxProgramToDoneUs);
                if (length > 0 && unsigned(length) < sizeof(timingSummary))
                    timingBytes = unsigned(length);
            }
        }

        uint32_t loss[7]{};
        if (sustainedBytes && sustained.retain && zorn26_scanout_loss_snapshot431(loss) &&
            loss[0] == sustained.startUs && loss[1] == sustained.attempts) {
            const int count = snprintf(lossSummary, sizeof(lossSummary), ",lo431=%x/%x/%x/%x/%x/%x/%x",
                loss[0], loss[1], loss[2], loss[3], loss[4], loss[5], loss[6]);
            if (count > 0 && unsigned(count) < sizeof(lossSummary))
                lossBytes = unsigned(count);
        }
    }
    // Give the selected desktop journal space before the final display reports.
    // Keep the final six progress slots available for scanout diagnostics.
    uint8_t journalByte = 0;
    ZornJournalSnapshot248 journal{};
    if (completedFrames < 24 &&
        zorn26_journal_snapshot248(journalCursor248, &journalByte, 1, &journal) &&
        journal.bytes && !journal.gaps) {
        sustainedBytes = stageBytes = lossBytes = rgbBytes = timingBytes = gapBytes = 0;
        cadenceBytes = longGapBytes = linkBytes = busyBytes = 0;
    }
    const unsigned reports = sustainedBytes + stageBytes + lossBytes + rgbBytes + timingBytes + gapBytes + cadenceBytes + longGapBytes + linkBytes + busyBytes;
    const unsigned journalCap = gapBytes && size < cap && reports < cap - size ? cap - reports : cap;
    const auto appendDisplay = [&](unsigned limit) {
        return Display::append(line, limit, size, displaySummary, displayBytes, touchSummary, touchBytes,
            [&](unsigned journalLimit) {
                return zorn_journal_append248(line, journalLimit, size, journalCursor248,
                                              zorn26_journal_snapshot248, zorn26_base64_encode);
            });
    };
    unsigned reportedSize = appendDisplay(journalCap);
    if (!reportedSize && journalCap < cap) reportedSize = appendDisplay(cap);
    size = reportedSize;
    // Reserve the sustained summary and any loss reason before the optional
    // stage breakdown and per-frame admission trace. Keep the wire field order.
    unsigned remaining = size < cap ? cap - size - 1 : 0;
    if (sustainedBytes > remaining) sustainedBytes = lossBytes = stageBytes = rgbBytes = timingBytes = gapBytes = 0;
    remaining -= sustainedBytes;
    if (lossBytes > remaining) lossBytes = 0;
    remaining -= lossBytes;
    if (rgbBytes > remaining) rgbBytes = 0;
    remaining -= rgbBytes;
    if (stageBytes > remaining) stageBytes = 0;
    remaining -= stageBytes;
    if (timingBytes > remaining) timingBytes = 0;
    remaining -= timingBytes;
    if (gapBytes > remaining) gapBytes = 0;
    remaining -= gapBytes;
    if (!rgbBytes || cadenceBytes > remaining) cadenceBytes = 0;
    remaining -= cadenceBytes;
    if (!gapBytes || longGapBytes > remaining) longGapBytes = 0;
    remaining -= longGapBytes;
    if (!sustainedBytes || !timingBytes || linkBytes > remaining) linkBytes = 0;
    remaining -= linkBytes;
    if (!linkBytes || busyBytes > remaining) busyBytes = 0;
    const unsigned queueCap = cap - sustainedBytes - lossBytes - stageBytes - rgbBytes - timingBytes -
        gapBytes - cadenceBytes - longGapBytes - linkBytes - busyBytes;
    // The original formatter appends display then touch immediately before
    // CRLF. Match the exact bytes so the companion cannot outlive its DSI field.
    if (displayBytes && size >= 2 + displayBytes + touchBytes &&
        memcmp(line + size - 2 - displayBytes - touchBytes, displaySummary, displayBytes) == 0) {
        Queue::Trace queue{};
        if (zorn26_queue_admission_snapshot397(queue) && queue.startUs == display[Display::StartUs] &&
            queue.count == display[Display::Completed]) {
            char summary[Queue::MaxBytes + 1];
            size = Queue::append(line, queueCap, size, summary, Queue::format(summary, queue, zorn26_base64_encode));
        }
    }

    size = Queue::append(line, cap, size, sustainedSummary, sustainedBytes);
    size = Queue::append(line, cap, size, stageSummary, stageBytes);
    size = Queue::append(line, cap, size, lossSummary, lossBytes);
    size = Queue::append(line, cap, size, rgbSummary, rgbBytes);
    size = Queue::append(line, cap, size, timingSummary, timingBytes);
    size = Queue::append(line, cap, size, gapSummary, gapBytes);
    size = Queue::append(line, cap, size, cadenceSummary, cadenceBytes);
    size = Queue::append(line, cap, size, longGapSummary, longGapBytes);
    size = Queue::append(line, cap, size, linkSummary, linkBytes);
    size = Queue::append(line, cap, size, busySummary, busyBytes);
    namespace Vig = ZornVigMediaGeometry;
    static_assert(__BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__);
    constexpr unsigned vigPrefix = sizeof(Vig::Prefix) - 1;
    constexpr unsigned vigBytes = vigPrefix + Vig::EncodedBytes;
    uint32_t vig[Vig::Words]{};
    if (size && size < cap && vigBytes < cap - size && zorn26_vig_geometry_snapshot475(vig)) {
        char payload[vigBytes + 1];
        memcpy(payload, Vig::Prefix, vigPrefix);
        zorn26_base64_encode(payload + vigPrefix, reinterpret_cast<const uint8_t *>(vig), sizeof(vig));
        size = Queue::append(line, cap, size, payload, vigBytes);
    }
    if(size){p->emittedPoint=point;zornCallbackEmitted222=callbackPoint;}
    uint32_t scan535[10]{};
    if (zorn26_snapshot_native_scan535(scan535)) {
        char payload[100];
        const int count = snprintf(payload, sizeof(payload), ",ns535=%x/%x/%x/%x/%x/%x/%x/%x/%x/%x",
            scan535[0],scan535[1],scan535[2],scan535[3],scan535[4],scan535[5],scan535[6],scan535[7],scan535[8],scan535[9]);
        if (count > 0 && unsigned(count) < sizeof(payload))
            size = ZornQueueAdmission397::append(line, cap, size, payload, unsigned(count));
    }
    char claim[24];
    const int claimBytes = snprintf(claim, sizeof(claim), ",sc548=%x", zorn26_single_claim_layers548());
    if (claimBytes > 0 && unsigned(claimBytes) < sizeof(claim))
        size = Queue::append(line, cap, size, claim, unsigned(claimBytes));
    if (scan535[1]) {
        uint32_t frame[10]{};
        if (!(completedFrames & 1u) && zorn26_snapshot_frame555(frame)) {
            constexpr unsigned encoded = 4*((sizeof(frame)+2)/3);
            char payload[7+encoded+1] = ",fs555=";
            zorn26_base64_encode(payload+7, reinterpret_cast<const uint8_t *>(frame), sizeof(frame));
            size = Queue::append(line, cap, size, payload, sizeof(payload)-1);
        }
    }
    bool emittedMatched563 = false;
    if (scan535[1]) {
        uint32_t matched[8]{};
        if ((completedFrames & 1u) && zorn26_snapshot_matched561(matched)) {
            constexpr unsigned encoded = 4*((sizeof(matched)+2)/3);
            char payload[7+encoded+1] = ",fm561=";
            zorn26_base64_encode(payload+7, reinterpret_cast<const uint8_t *>(matched), sizeof(matched));
            const unsigned before = size;
            size = Queue::append(line, cap, size, payload, sizeof(payload)-1);
            emittedMatched563 = size > before;
        }
        ordinaryCost549.observe(scan535[1]);
    }
    if (ordinaryCost549.count == 2) {
        constexpr char prefix[] = ",cw549=";
        constexpr unsigned encoded = 4 * ((sizeof(ordinaryCost549.rows) + 2) / 3);
        constexpr unsigned bytes = sizeof(prefix)-1 + encoded;
        if (size && size < cap && bytes < cap-size) {
            char payload[bytes+1];
            memcpy(payload, prefix, sizeof(prefix)-1);
            zorn26_base64_encode(payload + sizeof(prefix)-1,
                reinterpret_cast<const uint8_t *>(ordinaryCost549.rows), sizeof(ordinaryCost549.rows));
            size = Queue::append(line, cap, size, payload, bytes);
        }
    }
    if (ordinaryCost549.count == 2) {
        char payload[72] = ",wr550=";
        zorn26_base64_encode(payload+7, reinterpret_cast<const uint8_t *>(ordinaryCost549.waits),
                             sizeof(ordinaryCost549.waits));
        size = Queue::append(line, cap, size, payload, 71);
        char retired[] = ",er551=............";
        zorn26_base64_encode(retired + 7, reinterpret_cast<const uint8_t *>(ordinaryCost549.extraRetired),
                             sizeof(ordinaryCost549.extraRetired));
        size = Queue::append(line, cap, size, retired, sizeof(retired)-1);
        constexpr unsigned encoded = 4*((sizeof(ordinaryCost549.retryUs)+2)/3);
        char retry[7+encoded+1] = ",rt552=";
        zorn26_base64_encode(retry+7, reinterpret_cast<const uint8_t *>(ordinaryCost549.retryUs),
                             sizeof(ordinaryCost549.retryUs));
        size = Queue::append(line, cap, size, retry, sizeof(retry)-1);
        constexpr unsigned sampleBytes = 4*((sizeof(ordinaryCost549.observations)+2)/3);
        char sample[7+sampleBytes+1] = ",fo553=";
        zorn26_base64_encode(sample+7, reinterpret_cast<const uint8_t *>(ordinaryCost549.observations),
                             sizeof(ordinaryCost549.observations));
        size = Queue::append(line, cap, size, sample, sizeof(sample)-1);
        constexpr unsigned producerBytes = 4*((sizeof(ordinaryCost549.producerObservations)+2)/3);
        char producerSample[7+producerBytes+1] = ",pf554=";
        zorn26_base64_encode(producerSample+7, reinterpret_cast<const uint8_t *>(ordinaryCost549.producerObservations),
                             sizeof(ordinaryCost549.producerObservations));
        size = Queue::append(line, cap, size, producerSample, sizeof(producerSample)-1);
        // Retain both endpoint timestamps, including any preemption around the load.
        char mapPayload[7 + 44 + 1] = ",mp559=";
        static_assert(sizeof(ordinaryCost549.mapSamples) == 32);
        zorn26_base64_encode(mapPayload + 7, reinterpret_cast<const uint8_t *>(ordinaryCost549.mapSamples),
                             sizeof(ordinaryCost549.mapSamples));
        size = Queue::append(line, cap, size, mapPayload, sizeof(mapPayload)-1);
    }
    // Append only to packets that actually carried the matched fence. Leave
    // all established fields their existing priority in a nearly full packet.
    if (emittedMatched563) {
        char stamp[24];
        const int n = snprintf(stamp,sizeof(stamp),",rr563=%x",zorn26_snapshot_retired563());
        if (n > 0 && unsigned(n) < sizeof(stamp))
            size = Queue::append(line, cap, size, stamp, unsigned(n));
        uint32_t phases[3]{};
        if (zorn26_snapshot_release565(phases)) {
            char payload[7+16+1] = ",jr565=";
            zorn26_base64_encode(payload+7, reinterpret_cast<const uint8_t *>(phases), sizeof(phases));
            size = Queue::append(line, cap, size, payload, sizeof(payload)-1);
        }
    }
    return size;
}
struct ZornSerialProvider265 {
    enum {Bytes=ZornSerialShot265::Bytes,PacketHeader=ZornSerialShot265::PacketHeader};
    bool ready()const{return zorn26_serial_shot_ready265();}
    unsigned packet(char *out,unsigned cap,unsigned offset,const uint8_t (&tag)[16])const{return zorn26_serial_shot_packet265(out,cap,offset,tag);}
};
static bool zorn_cdc_defer_display_summary507(bool idle, unsigned normal, uint64_t uptimeUs,
                                               bool displayEnded, bool displayRestored, bool postRefresh)
{
    // Keep two slots for the asynchronous display result without delaying
    // GPU gates or changing the 30-normal-frame and 38-packet limits.
    return idle && normal >= 28 && normal < 30 && uptimeUs < 294000000 &&
           (!displayEnded || (displayRestored && !postRefresh));
}

extern "C" bool zorn26_cadence_sample570(unsigned, uint32_t (&)[ZornPostAutoRefresh479::Words]);
static unsigned cadencePacket571(char *line, unsigned cap, unsigned completed)
{
    // The USB consumer can finish its early packets before PID 1 finishes copying.
    // A terminal report must also work when there are no display cadence samples.
    static bool stagingReported = false;
    const int stage = __atomic_load_n(&native_staged_apps_stage, __ATOMIC_ACQUIRE);
    if (!stagingReported && (stage == -1 || stage == 2 || stage == 3)) {
        // Reuse the staging transfer, including when there are no cadence samples.
        static uint64_t firstTerminalUs;
        const uint64_t now = zornTsensTimeUS441();
        if (!firstTerminalUs) firstTerminalUs = now;
        const int activation = __atomic_load_n(&zorn26_launchd_activation_errno, __ATOMIC_ACQUIRE);
        if (activation < 0 && stage > 0 && now && now >= firstTerminalUs && now - firstTerminalUs < 2000000)
            return ZORN_CDC_PENDING270;
        const int bytes = snprintf(line, cap, "K80 NSTG26 %u %d/%d/%d/%d/%d\r\n", completed,
            stage, native_staged_apps_files, native_staged_apps_mib,
            native_staged_apps_failed, native_staged_apps_error);
        if (bytes > 0 && unsigned(bytes) < cap) {
            const int result = __atomic_load_n(&zorn26_session_dir_errno, __ATOMIC_ACQUIRE);
            const int index = __atomic_load_n(&zorn26_session_dir_index, __ATOMIC_ACQUIRE);
            const int extra = snprintf(line + bytes, cap - unsigned(bytes), "K80 SDIR26 %u %d/%d/%d\r\n",
                completed, index, result, activation);
            if (extra <= 0 || unsigned(extra) >= cap - unsigned(bytes)) return 0;
            stagingReported = true;
            return unsigned(bytes + extra);
        }
    }

    namespace S = ZornPostAutoRefresh479;
    static unsigned cursor = 0; // sole CDC consumer
    uint32_t sample[S::Words]{};
    const unsigned batch = cursor ? 16 : 1;
    uint32_t post[S::Words]{};
    const bool ended = zorn26_post_refresh_snapshot479(post);
    if ((!ended && !zorn26_cadence_sample570(cursor + batch - 1, sample)) ||
        !zorn26_cadence_sample570(cursor, sample)) return ZORN_CDC_PENDING270;
    const int header = snprintf(line, cap, "K80 CAD571 %u %llu %016llx\r\n", completed,
        (unsigned long long)zornTsensTimeUS441(),
        (unsigned long long)__atomic_load_n(&zornTsensLatest441, __ATOMIC_ACQUIRE));
    if (header <= 0 || unsigned(header) >= cap) return 0;
    unsigned used = unsigned(header);
    unsigned count = 0;
    while (cap - used >= 96 && count < 32 && zorn26_cadence_sample570(cursor, sample)) {
        int n = snprintf(line + used, cap - used, "K80 CADS571 %u %x %u %u %u %u %u\r\n",
            cursor, sample[S::Config], sample[S::BeginUs], sample[S::EndUs],
            sample[S::InterfaceFrames], sample[S::MdpFrames], sample[S::CopiedAfter] - sample[S::CopiedBefore]);
        if (n <= 0 || unsigned(n) >= cap - used) return 0;
        used += unsigned(n);
        ++cursor;
        ++count;
    }
    return count ? used : 0;
}
static unsigned zorn_gpu_serial_next265(void *cookie,char *line,unsigned cap,unsigned completed){
    unsigned enabled=0;
    const bool selected=PE_parse_boot_argn("zorn26_gpu_cdc",&enabled,sizeof(enabled)) && enabled==1;
    const bool idle=selected && zorn_serial_idle265(cookie);
    // Reserve the last 22 logical transfers exclusively for the trace.
    // 300 samples fit in 1 first packet + 19 full batches + 1 final partial.
    // Enter only after both diagnostic callback gates have completed.
    if (idle && completed >= 16) {
        {
            if (const unsigned n = ZornSwipeBench26::next(line, cap)) return n;
            const unsigned perfBytes = zorn26PerfTelemetryLine(line, cap);
            if (perfBytes) return perfBytes;
        }
        {
            unsigned used = 0;
            for (unsigned i = 0; i < 8; ++i) {
                const unsigned bytes = zorn_mpss_packet(line + used, cap - used);
                if (!bytes) break;
                used += bytes;
            }
            if (used) return used;
        }
        static int32_t lastBtnIrq = -1, lastBtnRep = -1, lastHal = -9999;
        static uint32_t lastBtnRaw = 0xffffffffu, lastLmask = 0xffffffffu;
        const int32_t curIrq = zorn_buttons_stats[1];
        const int32_t curRep = zorn_buttons_stats[2];
        const uint32_t curRaw = __atomic_load_n(&zorn_buttons_raw_rt, __ATOMIC_RELAXED);
        const uint32_t curLmask = __atomic_load_n(&zorn_buttons_last_mask, __ATOMIC_RELAXED);
        const int32_t curHal = __atomic_load_n(&zorn_null_audio_hal_status, __ATOMIC_RELAXED);
        if (curIrq != lastBtnIrq || curRep != lastBtnRep || curRaw != lastBtnRaw || curLmask != lastLmask || curHal != lastHal) {
            lastBtnIrq = curIrq; lastBtnRep = curRep; lastBtnRaw = curRaw; lastLmask = curLmask; lastHal = curHal;
            const int n = snprintf(line, cap, "K80 BTN26 st=%d irq=%d rep=%d mask=%x lmask=%x pon=%02x gpio=%02x spur=%d hal=%d\r\n",
                (int)zorn_buttons_stats[0], (int)curIrq, (int)curRep, (unsigned)zorn_buttons_stats[3],
                (unsigned)curLmask, (unsigned)((curRaw >> 8) & 0xffu), (unsigned)(curRaw & 0xffu),
                (int)zorn_buttons_stats[9], (int)curHal);
            if (n > 0 && unsigned(n) < cap) return unsigned(n);
        }
        {
            char wlog[160];
            unsigned used = 0;
            for (unsigned wi = 0; wi < 12u && used + 180u < cap; ++wi) {
                if (!zorn_wifi_log_pop(wlog, sizeof wlog)) break;
                const int n = snprintf(line + used, cap - used, "K80 WIFILOG %s\r\n", wlog);
                if (n <= 0 || used + unsigned(n) >= cap) break;
                used += unsigned(n);
            }
            if (used > 0) return used;
        }
        static uint32_t lastWifiSt = 0xdeadbeefu;
        static uint32_t lastWifiSub = 0xdeadbeefu;
        const uint32_t curWifiSt = __atomic_load_n(&zorn_wifi_stats[0], __ATOMIC_RELAXED);
        const uint32_t curWifiSub = (zorn_wifi_stats[8] << 16) ^ zorn_wifi_stats[9] ^ zorn_wifi_stats[10];
        if (curWifiSt != lastWifiSt || curWifiSub != lastWifiSub) {
            lastWifiSt = curWifiSt;
            lastWifiSub = curWifiSub;
            const int n = snprintf(line, cap, "K80 WIFI26 st=%d rails=%x off=%x phy=%x ltssm=%x/%x ep=%08x bar=%08x mhi=%08x/%08x/%x ms=%u\r\n",
                (int)curWifiSt, (unsigned)zorn_wifi_stats[1], (unsigned)zorn_wifi_stats[2],
                (unsigned)zorn_wifi_stats[3], (unsigned)zorn_wifi_stats[4], (unsigned)zorn_wifi_stats[5],
                (unsigned)zorn_wifi_stats[6], (unsigned)zorn_wifi_stats[7], (unsigned)zorn_wifi_stats[8],
                (unsigned)zorn_wifi_stats[9], (unsigned)zorn_wifi_stats[10], (unsigned)zorn_wifi_stats[11]);
            if (n > 0 && unsigned(n) < cap) return unsigned(n);
        }
        static uint32_t lastIrisSig = 0xdeadbeefu;
        const uint32_t curIrisSig =
            (uint32_t(zorn_iris_stats[0]) & 0xffu) ^
            (uint32_t(zorn_iris_stats[5]) << 8) ^
            (uint32_t(zorn_iris_stats[18]) << 12) ^
            (uint32_t(zorn_iris_stats[8]) << 24) ^
            (uint32_t(zorn_iris_stats[9]) << 28) ^
            (vt_paravirt_stage << 16) ^
            (vt_paravirt_opens << 20) ^
            vt_paravirt_messages ^ vt_host_frames_out ^ vt_host_errors;
        if (curIrisSig != lastIrisSig) {
            lastIrisSig = curIrisSig;
            const int n = snprintf(line, cap,
                "K80 IRIS26 st=%d err=%d mmu=%x irq=%d/%d core=%d/%x sr=%d/%d fw=%d cc=%x scm=%d/%d si=%d ctrl=%x vt=%u/%u/%u f=%u/%u/%u ver=%s\r\n",
                (int)zorn_iris_stats[0], (int)zorn_iris_stats[1], (unsigned)zorn_iris_stats[2],
                (int)zorn_iris_stats[3], (int)zorn_iris_stats[4],
                (int)zorn_iris_stats[5], (unsigned)zorn_iris_stats[6],
                (int)zorn_iris_stats[8], (int)zorn_iris_stats[9],
                (int)zorn_iris_stats[10], (unsigned)zorn_iris_stats[11],
                (int)zorn_iris_stats[12], (int)zorn_iris_stats[13],
                (int)zorn_iris_stats[18], (unsigned)zorn_iris_stats[19],
                (unsigned)vt_paravirt_stage, (unsigned)vt_paravirt_opens, (unsigned)vt_paravirt_messages,
                (unsigned)vt_host_frames_in, (unsigned)vt_host_frames_out, (unsigned)vt_host_errors,
                zorn_iris_fw_version[0] ? zorn_iris_fw_version : "-");
            if (n > 0 && unsigned(n) < cap) return unsigned(n);
        }
        static uint32_t lastAudioSig = 0xdeadbeefu;
        const uint32_t pingPacked = zorn_audio_ar_diag[6];
        const uint32_t pingOk = pingPacked & 0xffffu;
        const uint32_t pingFail = pingPacked >> 16;
        const uint32_t pingSig = ((pingFail <= 4u ? pingFail : (4u + (pingFail >> 3))) << 16) ^
                                 (pingOk <= 4u ? pingOk : (4u + (pingOk >> 4)));
        const uint32_t curAudioSig =
            (uint32_t(zorn_audio_stats[0]) & 0xffu) ^
            uint32_t(zorn_audio_stats[1]) ^
            (uint32_t(zorn_audio_stats[3]) << 8) ^
            (uint32_t(zorn_audio_stats[9]) << 12) ^
            (uint32_t(zorn_audio_stats[11]) << 18) ^
            (uint32_t(zorn_audio_stats[12]) << 20) ^
            ((uint32_t(zorn_audio_stats[13]) >> 8) << 22) ^
            uint32_t(zorn_audio_stats[4] ^ zorn_audio_stats[5] ^ zorn_audio_stats[6] ^ zorn_audio_stats[7]) ^
            uint32_t((zorn_audio_svc_stats[0] << 1) ^ (zorn_audio_svc_stats[1] << 4) ^ (zorn_audio_svc_stats[3] << 7) ^ (zorn_audio_svc_stats[6] << 10)) ^
            (uint32_t(zorn_audio_svc_stats[7]) << 16) ^
            (zorn_audio_ar_diag[7] << 20) ^
            (pingSig << 3);
        if (curAudioSig != lastAudioSig) {
            lastAudioSig = curAudioSig;
            uint32_t fifo[4] = { 0, 0, 0, 0 };
            houji_adsp_glink_fifo(fifo);
            const int n = snprintf(line, cap,
                "K80 AUDIO26 st=%d err=%x se=%x pa=%x id6c=%x id6d=%x id34=%x id35=%x mod=%d adsp=%d/%d/%d gl=%d spf=%d/%d i2ce=%x svc=%d/%d/%d/%d/%d/%d glink=%d/%d/%d/%x/%x/%x ar=%u/%x/%u/%x/%x/%u/%u ping=%u/%u alive=%u fifo=%x/%x/%x/%x txt=%.32s\r\n",
                (int)zorn_audio_stats[0], (unsigned)zorn_audio_stats[1], (unsigned)zorn_audio_stats[2],
                (unsigned)zorn_audio_stats[3], (unsigned)zorn_audio_stats[4], (unsigned)zorn_audio_stats[5],
                (unsigned)zorn_audio_stats[6], (unsigned)zorn_audio_stats[7], (int)zorn_audio_stats[8],
                (int)zorn_audio_stats[9], (int)zorn_audio_stats[10], (int)zorn_audio_stats[15],
                (int)zorn_audio_stats[11], (int)zorn_audio_stats[12], (int)zorn_audio_stats[13],
                (unsigned)zorn_audio_stats[14],
                (int)zorn_audio_svc_stats[0], (int)zorn_audio_svc_stats[1], (int)zorn_audio_svc_stats[2],
                (int)zorn_audio_svc_stats[3], (int)zorn_audio_svc_stats[6], (int)zorn_audio_svc_stats[7],
                (int)native_adsp_stats[2], (int)native_adsp_stats[9], (int)native_adsp_stats[10],
                (unsigned)native_adsp_stats[11], (unsigned)native_adsp_stats[3], (unsigned)native_adsp_stats[15],
                (unsigned)zorn_audio_ar_diag[0], (unsigned)zorn_audio_ar_diag[1], (unsigned)zorn_audio_ar_diag[2],
                (unsigned)zorn_audio_ar_diag[3], (unsigned)zorn_audio_ar_diag[4], (unsigned)zorn_audio_ar_diag[5],
                (unsigned)zorn_audio_ar_diag[7],
                (unsigned)pingOk, (unsigned)pingFail, (unsigned)zorn_audio_ar_diag[8],
                (unsigned)fifo[0], (unsigned)fifo[1], (unsigned)fifo[2], (unsigned)fifo[3],
                native_adsp_text[0] ? native_adsp_text : "-");
            if (n > 0 && unsigned(n) < cap) return unsigned(n);
        }
        {
            static uint32_t lastDiagSig = 0xdeadbeefu;
            const volatile uint32_t *d = reinterpret_cast<const volatile uint32_t *>(zorn_audio_diag());
            if (d) {
                // ZornAudioDiag layout: [0]=count, [1]=loads, [2..33]=selector[32], [34..65]=where[32],
                // [66]=volume_milli, [67]=volume_sets, [68]=mix_peak, [69..70]=ahead, [71]=io_frames, [72]=writes
                const uint32_t cnt = d[0], loads = d[1], volm = d[66], vols = d[67], mpk = d[68], wr = d[72], seen = d[73];
                const uint32_t sio = d[75], isset = d[76], setp = d[77];
                const uint32_t sp_o = d[78], sp_s = d[79], sp_r = d[80], sp_sz = d[81];
                const uint32_t sig = (cnt << 16) ^ (loads << 12) ^ (vols << 4) ^ (wr >> 6) ^ volm ^ (seen << 20) ^ (sio << 8) ^ (isset << 2) ^ (setp << 6) ^ sp_s ^ (mpk >> 4);
                if (sig != lastDiagSig && (loads || cnt || vols || wr || seen || sio || isset || setp)) {
                    lastDiagSig = sig;
                    const int n = snprintf(line, cap,
                        "K80 AUDIODBG loads=%u unk=%u vol=%u/%u pk=%u wr=%u seen=%x sio=%u is=%u sp=%u(%u:%x:%x:%u) u=%x/%x,%x/%x,%x/%x,%x/%x\r\n",
                        loads, cnt, volm, vols, mpk, wr, seen, sio, isset, setp, sp_o, sp_s, sp_r, sp_sz,
                        d[2], d[34], d[3], d[35], d[4], d[36], d[5], d[37]);
                    if (n > 0 && unsigned(n) < cap) return unsigned(n);
                }
            }
        }
        return cadencePacket571(line, cap, completed);
    }
    // At most one pause, only after the GPU and callback gates have finished.
    // Two previously empty packets at slots 17 and 18 cost the tail of the
    // second backboardd timing report. Leave both final display slots intact.
    if (idle && zornSerialMux265.normal == 17 && !zorn26_serial_shot_ready265()) {
        static uint64_t firstPollUs = 0; // This CDC mux has one consumer.
        const uint64_t now = zornTsensTimeUS441();
        if (!firstPollUs) firstPollUs = now;
        uint8_t byte = 0;
        ZornJournalSnapshot248 journal{};
        const bool available = zorn26_journal_snapshot248(0, &byte, 1, &journal);
        if (now && now >= firstPollUs && now - firstPollUs < 18000000 && now < 130000000 &&
            (!available || (!journal.gaps && !journal.exited && journal.published < 1536)))
            return ZORN_CDC_PENDING270;
    }
    if (idle && !zorn26_serial_shot_ready265()) {
        uint32_t refresh[ZornPostAutoRefresh479::Words]{};
        if (zorn26_post_refresh_snapshot479(refresh)) {
            zorn26_serial_shot_request265();
            if (zornSerialMux265.normal >= 30 && zornTsensTimeUS441() < 250000000)
                return ZORN_CDC_PENDING270;
        }
    }
    if (idle && zornSerialMux265.normal >= 28 && zornSerialMux265.normal < 30) {
        namespace Display = ZornEarlyDsiTiming381;
        uint32_t display[Display::Words]{};
        uint32_t refresh[ZornPostAutoRefresh479::Words]{};
        const bool ended = zorn26_early_dsi_snapshot381(display);
        const bool restored = ended && display[Display::Status] == ZornScanoutTrace348::Restored;
        if (zorn_cdc_defer_display_summary507(idle, zornSerialMux265.normal, zornTsensTimeUS441(),
                ended, restored, restored && zorn26_post_refresh_snapshot479(refresh)))
            return ZORN_CDC_PENDING270;
    }
    const ZornSerialProvider265 actual{};
    return zornSerialMux265.ZornUiSceneMux269::next(cookie,line,cap,completed,zorn_gpu_progress_next201,
        actual,ZornUiSceneProvider269{},kZornPlatformRecordTrial,idle);
}
static void zorn_gpu_progress_cdc201(ZornUfsOwner26 *owner){
    unsigned enabled=0;
    if(!PE_parse_boot_argn("zorn26_gpu_cdc",&enabled,sizeof(enabled)) || enabled!=1)return;
    struct Registers {
        vm_offset_t dwc=0;
        vm_offset_t map(vm_offset_t address,vm_size_t size){
            const auto p=ml_io_map(address,size);if(address==0x0a600000)dwc=p;return p;
        }
        uint32_t read(vm_offset_t address,unsigned offset){return ml_io_read32(address+offset);}
    } regs;
    ZornUsbCdcProbe26::Snapshot snapshot{};
    if(ZornUsbCdcProbe26::inspect(regs,snapshot)!=ZornUsbCdcProbe26::Result::IdentityRoute)return;
    zornProgress201.owner=owner;
    unsigned prearmed = 0, watchdog = 0;
    if (zorn_early_mode252() == 1 &&
        PE_parse_boot_argn("zorn26_prearmed_recovery", &prearmed, sizeof(prearmed)) && prearmed == 1 &&
        PE_parse_boot_argn("zorn_wdt", &watchdog, sizeof(watchdog)) && watchdog == 1) {
        thread_t thermal = THREAD_NULL;
        if (kernel_thread_start(zornTsensWorker441, nullptr, &thermal) == KERN_SUCCESS && thermal)
            thread_deallocate(thermal);
    }
    const unsigned result=zorn26_cdc_stream201(regs.dwc,zorn_gpu_serial_next265,&zornProgress201);
    IOLog("K80 GPU progress CDC result=%u\n",result);
}


static void zorn_gpu_early_worker252(void *context, wait_result_t)
{
    auto *owner = static_cast<ZornUfsOwner26 *>(context);
    bool entered = false;
    if (zorn_early_mode252() == 1 && preemption_enabled() && !ml_at_interrupt_context() &&
        ml_get_interrupts_enabled() && owner->readStatus().phase == ZornUfsOwner26::Phase::RootRegistered) {
        zorn26_boot_stage328(0xa5);
        Hjt26Reason milestone{};
        char text[96]{};
        const unsigned online = __atomic_load_n(&processor_avail_count, __ATOMIC_RELAXED);
        const int bytes = snprintf(text, sizeof(text), "K80 GPU early332: root=1; cpu_online=%u; gpu=pending", online);
        if (bytes > 0 && size_t(bytes) < sizeof(text)) {
            hjt26_capture(&milestone, text, kZornPlatformRecordTrial);
            ZornUfsCore26::PlatformRecordObservation observed{};
            const auto raw = ZornUfsCore26::persistPlatformRecordOnce(milestone.record, observed);
            if (!raw && observed.writeReturned && observed.readbackReturned && observed.readbackMatched) {
                __atomic_store_n(&zornEarlyTicks252, mach_absolute_time(), __ATOMIC_RELEASE);
                __atomic_fetch_or(&zornEarlyFlags252, 8u | 16u | 32u | 64u, __ATOMIC_RELEASE);
                zorn26_boot_stage328(0xa6);
                entered = true;
                zorn_gpu_progress_cdc201(owner);
            } else zorn26_boot_stage328(0xae);
        }
    }
    if (!entered) __atomic_fetch_or(&zornEarlyFlags252, 0x80000000u, __ATOMIC_RELEASE);
    owner->release();
    (void)thread_terminate(current_thread());
    panic("K80 early GPU worker termination returned");
}
static void zorn_gpu_early_schedule252(ZornUfsOwner26 *owner){
 unsigned empty=0;
 if(!owner || zorn_early_mode252()!=1 ||
    !__atomic_compare_exchange_n(&zornEarlyFlags252,&empty,1u,false,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE))return;
 owner->retain();thread_t worker=THREAD_NULL;
 const auto raw=kernel_thread_start(zorn_gpu_early_worker252,owner,&worker);
 if(raw==KERN_SUCCESS && worker!=THREAD_NULL){
  __atomic_fetch_or(&zornEarlyFlags252,2u,__ATOMIC_RELEASE);thread_deallocate(worker);
 }else{
  __atomic_fetch_or(&zornEarlyFlags252,0x80000000u,__ATOMIC_RELEASE);
  if(raw!=KERN_SUCCESS)owner->release();
  // Success without a handle may still have a running worker: retain and do
  // not retry, reroute CDC or infer it never ran.
 }
}

static void zorn_touch_checkpoint_worker26(void *context,wait_result_t)
{
    auto *owner=static_cast<ZornUfsOwner26 *>(context);
    constexpr unsigned kK80CPUCount = 8;
    processor_cpu_load_info_data_t first[kK80CPUCount]{};
    processor_t processors[kK80CPUCount]{};
    IOSleep(25000);
    const int maxCPU = ml_get_max_cpu_number();
    for (unsigned cpu = 0; cpu < kK80CPUCount && int(cpu) <= maxCPU; ++cpu) {
        const auto processor = cpu_to_processor(int(cpu));
        if (processor && zorn_cpu_load_sample26(processor, first[cpu])) processors[cpu] = processor;
    }

    IOSleep(20000);
    unsigned valid = 0;
    natural_t user[kK80CPUCount]{};
    natural_t system[kK80CPUCount]{};
    for (unsigned cpu = 0; cpu < kK80CPUCount; ++cpu) {
        const auto processor = processors[cpu];
        if (!processor || processor != cpu_to_processor(int(cpu))) continue;
        processor_cpu_load_info_data_t last{};
        if (!zorn_cpu_load_sample26(processor, last)) continue;
        if (last.cpu_ticks[CPU_STATE_USER] < first[cpu].cpu_ticks[CPU_STATE_USER] ||
            last.cpu_ticks[CPU_STATE_SYSTEM] < first[cpu].cpu_ticks[CPU_STATE_SYSTEM]) continue;
        valid |= 1u << cpu;
        user[cpu] = last.cpu_ticks[CPU_STATE_USER] - first[cpu].cpu_ticks[CPU_STATE_USER];
        system[cpu] = last.cpu_ticks[CPU_STATE_SYSTEM] - first[cpu].cpu_ticks[CPU_STATE_SYSTEM];
    }
    if(zorn_early_mode252()!=0){
        const unsigned online=__atomic_load_n(&processor_avail_count,__ATOMIC_RELAXED);
        zorn_cpu_publish252(valid,online,user,system);
        // The early worker owns the single persisted pre-GPU record and CDC.
        // Keep the actual original 25s/45s samples, with pending explicit before
        // this point, instead of fabricating their completion at root EL0.
        IOLog("K80 early252 CPU samples: online=%u valid=%x user=%x/%x/%x/%x/%x/%x/%x/%x system=%x/%x/%x/%x/%x/%x/%x/%x\n",
          online,valid,user[0],user[1],user[2],user[3],user[4],user[5],user[6],user[7],
          system[0],system[1],system[2],system[3],system[4],system[5],system[6],system[7]);
        owner->release();(void)thread_terminate(current_thread());panic("K80 early CPU sampler termination returned");
    }
    unsigned checkpoint45=0,cdc=0;
    // Dedicated GPU-only validation schedule. Original25s/45s CPU samples,
    // RootRegistered check,full persisted checkpoint and pre-GPU CDC gates stay.
    // The default retains the150s touch/UI observation schedule.
    const bool earlyGpu=PE_parse_boot_argn("-g45",&checkpoint45,sizeof(checkpoint45)) && checkpoint45==1 &&
        PE_parse_boot_argn("zorn26_gpu_cdc",&cdc,sizeof(cdc)) && cdc==1;
    if(!earlyGpu)IOSleep(105000);
    if(owner->readStatus().phase==ZornUfsOwner26::Phase::RootRegistered){
        const auto fb=zorn26_framebuffer_progress();
        ZornSBLifecycle26 sb{};
        zorn26_sb_snapshot(&sb);
        const auto count=[](uint64_t value) -> unsigned {
            return value>255 ? 255 : unsigned(value);
        };
        const unsigned ui=(unsigned(sb.pid>0)<<23) | (unsigned(sb.exitState!=0)<<22) |
            (unsigned(earlyGpu)<<16) | (count(fb.backboardSwapEnds)<<8) | count(fb.pixelCopies);
        Hjt26Reason milestone={};
        char text[sizeof(milestone.record.text)]{};
        const unsigned online = __atomic_load_n(&processor_avail_count, __ATOMIC_RELAXED);
        const int prefix = snprintf(text, sizeof(text),
            "cpu_online=%u; cpumask=%02x; ticks=%08x/%08x,%08x/%08x,%08x/%08x,%08x/%08x,"
            "%08x/%08x,%08x/%08x,%08x/%08x,%08x/%08x; ",
            online, valid, user[0], system[0], user[1], system[1], user[2], system[2], user[3], system[3],
            user[4], system[4], user[5], system[5], user[6], system[6], user[7], system[7]);
        int length = -1;
        if (prefix > 0 && size_t(prefix) < sizeof(text)) {
            int body = ZornTouchFormatTrialSnapshot26(text + prefix, sizeof(text) - prefix);
            if (body > 0 && size_t(body) < sizeof(text) - prefix) {
                constexpr char label[] = "K80 FT3683: ";
                if (!strncmp(text + prefix, label, sizeof(label) - 1)) {
                    body -= sizeof(label) - 1;
                    memmove(text + prefix, text + prefix + sizeof(label) - 1, body + 1);
                }
                length = prefix + body;
                const int extra=snprintf(text+length,sizeof(text)-size_t(length),"; u=%06x",ui);
                if(extra!=10 || size_t(extra)>=sizeof(text)-size_t(length)){
                    owner->release();
                    (void)thread_terminate(current_thread());
                    panic("K80 invalid UI census size");
                }
                length+=extra;
                const int gpu = zorn_gpu_checkpoint26(text + length, sizeof(text) - length);
                if (gpu >= 0 && size_t(gpu) < sizeof(text) - length) length += gpu;
                else text[length] = '\0';
            }
        }
        if(length>0 && size_t(length)<sizeof(text)){
            hjt26_capture(&milestone,text,kZornPlatformRecordTrial);
            ZornUfsCore26::PlatformRecordObservation observed;
            const auto raw=ZornUfsCore26::persistPlatformRecordOnce(milestone.record,observed);
            IOLog("K80 FT3683 snapshot raw=%08x write=%u read=%u matched=%u\n",raw,
                observed.writeReturned,observed.readbackReturned,observed.readbackMatched);
            if (raw == kIOReturnSuccess && observed.readbackMatched) {
                zorn_gpu_progress_cdc201(owner);
            }
        }
    }
    owner->release();
    (void)thread_terminate(current_thread());panic("K80 FT3683 checkpoint worker returned");
}
extern "C" unsigned zorn26_rsc_stage_snapshot(void);
static void zorn_rsc_checkpoint_worker26(void *context,wait_result_t)
{
    auto *owner=static_cast<ZornUfsOwner26 *>(context);
    IOSleep(25000);
    const auto actual=owner->readStatus();
    if(actual.phase==ZornUfsOwner26::Phase::RootRegistered){
        const unsigned word=zorn26_rsc_stage_snapshot();
        char text[160]{};
        snprintf(text,sizeof(text),"K80 RSC checkpoint25: word=%x; zero=unreached else stage=word-1; actual PID1 EL0; enable clocks GMU GPU off",word);
        Hjt26Reason milestone={};hjt26_capture(&milestone,text,kZornPlatformRecordTrial);
        ZornUfsCore26::PlatformRecordObservation observed;
        const auto raw=ZornUfsCore26::persistPlatformRecordOnce(milestone.record,observed);
        IOLog("K80 RSC checkpoint snapshot raw=%08x write=%u read=%u matched=%u\n",raw,observed.writeReturned,observed.readbackReturned,observed.readbackMatched);
    }
    owner->release();
    (void)thread_terminate(current_thread());panic("K80 RSC checkpoint worker returned");
}
#include "ZornUiDesktopGate272.inc"
#include "ZornUiMenuProgress274.inc"
// Actual PID1 EL0 BSD-system-call entry;no syscall result or user arguments logged.
extern "C" uint32_t ZornBootPresenterRefusal26(void);
extern "C" IOReturn ZornBootPresenterPatternResult26(uint32_t *,uint64_t *);
extern "C" void zorn_ufs_root_EL0_record26(int actualMountedDevice)
{
    static uint32_t attempted=0;
    if(__atomic_load_n(&attempted,__ATOMIC_ACQUIRE))return;
    int selected=0,root=0,header=0,mount=0,image=0;
    int presenter=0,cpu=0;
    const bool wantProgress=zorn26_userland_progress_enabled();
    unsigned checkpoint=0;
    const bool wantRscCheckpoint=PE_parse_boot_argn("zorn26_rsc_checkpoint_record",&checkpoint,sizeof(checkpoint)) && checkpoint==1;
    const bool wantEL0=PE_parse_boot_argn("zorn26_root_EL0_record",&selected,sizeof(selected)) && selected==1;
    const bool wantPresenter=PE_parse_boot_argn("zorn26_presenter_record",&presenter,sizeof(presenter)) && presenter==1;
    unsigned board=0;
    const bool wantBoard=PE_parse_boot_argn("zorn26_gpu_board_record",&board,sizeof(board)) && board==1;
    unsigned touch=0;
    const bool wantTouch=PE_parse_boot_argn("zorn26_touch_record",&touch,sizeof(touch)) && touch==1;
    if(unsigned(wantEL0)+unsigned(wantPresenter)+unsigned(wantBoard)+unsigned(wantProgress)+unsigned(wantTouch)!=1)return;
    if(wantTouch){
        unsigned selected=0,installed=0;
        if(!PE_parse_boot_argn("zorn26_touch",&selected,sizeof(selected)) || selected!=1 ||
           !PE_parse_boot_argn("zorn26_installed_root_trial",&installed,sizeof(installed)) || installed!=1)return;
    }
    if(wantRscCheckpoint && !wantBoard)return;
    if(wantPresenter && (!PE_parse_boot_argn("zorn26_cpu_presenter",&cpu,sizeof(cpu)) || cpu!=1))return;
    if(!PE_parse_boot_argn("zorn26_root",&root,sizeof(root)) || root!=1 ||
       (PE_parse_boot_argn("zorn26_root_record",&header,sizeof(header)) && header) ||
       (PE_parse_boot_argn("zorn26_root_mount_record",&mount,sizeof(mount)) && mount) ||
       (PE_parse_boot_argn("zorn26_root_init_record",&image,sizeof(image)) && image))return;
    if(!preemption_enabled() || ml_at_interrupt_context() || !ml_get_interrupts_enabled())return;
    auto *owner=__atomic_load_n(&rootLookupOwner,__ATOMIC_ACQUIRE);
    if(!owner)return;
    const auto actual=owner->readStatus();
    if(actual.phase!=ZornUfsOwner26::Phase::RootRegistered || !actual.rootBindReturned ||
       !actual.root.registrationReturned || actual.root.device==static_cast<dev_t>(-1) ||
       actual.root.device!=static_cast<dev_t>(actualMountedDevice))return;
    zorn26_quiet_iokit_daemon_busy301();
    if(wantTouch){
        if(zorn_early_mode252()==2)return; // malformed early selection never falls back to GPU work
        uint32_t empty=0;
        if(!__atomic_compare_exchange_n(&attempted,&empty,1u,false,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE))return;
        if(zorn_early_mode252()==1){
            zorn26_boot_stage328(0xa4);
            zorn_gpu_early_schedule252(owner);
            // Actual root device/PID1 EL0/preemption checks above still apply.
            // Passive CPU snapshots of the physical FT3683 and GPU paths.
            // The manual observation worker submits no HID events.
            zorn26_ui_menu_schedule313(IOService::getPlatform());
        }
        owner->retain();thread_t worker=THREAD_NULL;
        const auto raw=kernel_thread_start(zorn_touch_checkpoint_worker26,owner,&worker);
        if(raw==KERN_SUCCESS && worker!=THREAD_NULL){thread_deallocate(worker);return;}
        // Keep the reference if scheduling returned success without a handle.
        if(raw!=KERN_SUCCESS)owner->release();
        IOLog("K80 FT3683 checkpoint worker scheduling: raw=%d handle=%u\n",raw,worker!=THREAD_NULL);
        return;
    }
    if(wantRscCheckpoint){
        uint32_t empty=0;
        if(!__atomic_compare_exchange_n(&attempted,&empty,1u,false,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE))return;
        owner->retain();thread_t worker=THREAD_NULL;
        const auto raw=kernel_thread_start(zorn_rsc_checkpoint_worker26,owner,&worker);
        if(raw==KERN_SUCCESS){thread_deallocate(worker);return;}
        owner->release();IOLog("K80 RSC checkpoint worker scheduling failed: %d\n",raw);return;
    }
    if(wantProgress){
        uint32_t empty=0;
        if(!__atomic_compare_exchange_n(&attempted,&empty,1u,false,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE))return;
        owner->retain();thread_t worker=THREAD_NULL;
        const auto raw=kernel_thread_start(zorn_userland_progress_worker26,owner,&worker);
        if(raw==KERN_SUCCESS){thread_deallocate(worker);return;}
        owner->release();IOLog("K80 userland progress worker scheduling failed: %d\n",raw);return;
    }
    ZornPresenterStartupSnapshot26 presenterResult;
    if(wantPresenter){
        if(!zorn26_cpu_presenter_snapshot26(presenterResult))return;
        if(presenterResult.scheduleRaw==kIOReturnSuccess &&
           (!presenterResult.statusReturned || !presenterResult.status.creationReturned))return;
    }
    ZornGen7PlatformBoardStatus26 boardResult;
    if(wantBoard){
        unsigned boardSelected=0;
        if(!PE_parse_boot_argn("zorn26_gpu_board_stage",&boardSelected,sizeof(boardSelected)) || boardSelected!=1 ||
           !zorn26_gpu_board_platform_status(boardResult))return;
    }
    unsigned sourceRead=0;
    const bool wantCommandDb=wantBoard && PE_parse_boot_argn("zorn26_commanddb_source_read",&sourceRead,sizeof(sourceRead)) && sourceRead==1;
    IOReturn commandDbSubmission=kIOReturnNotReady;ZornGen7CommandDbStatus26 commandDbResult;
    if(wantCommandDb){
        if(!zorn26_gpu_platform_commanddb_observation_submission(commandDbSubmission))return;
        if(commandDbSubmission==kIOReturnSuccess && !zorn26_gpu_platform_commanddb_observation_status(commandDbResult))return;
    }
    unsigned resources=0,resourcesOnly=0,rscRead=0,managed=0;
    const bool wantManaged=wantBoard && PE_parse_boot_argn("zorn26_rsc_managed",&managed,sizeof(managed)) && managed==1;
    const bool wantRsc=wantBoard &&
        PE_parse_boot_argn("zorn26_commanddb_resources",&resources,sizeof(resources)) && resources==1 &&
        PE_parse_boot_argn("zorn26_commanddb_resources_only",&resourcesOnly,sizeof(resourcesOnly)) && resourcesOnly==1 &&
        PE_parse_boot_argn("zorn26_rsc_layout_read",&rscRead,sizeof(rscRead)) && rscRead==1;
    if(wantRsc && wantCommandDb)return;
    bool resourceSubmissionReturned=false,rscReturned=false;IOReturn resourceSubmission=kIOReturnNotReady,rscRaw=kIOReturnNotReady;
    ZornGen7CommandDbCapturedStatus26 captured;ZornGen7RscControllerStatus26 rsc;
    if(wantRsc && boardResult.setupRaw==kIOReturnSuccess && boardResult.preparationReturned &&
       boardResult.preparationRaw==kIOReturnSuccess && boardResult.stage.phase==ZornGen7BoardPreparedPhase26){
        resourceSubmissionReturned=zorn26_gpu_platform_captured_commanddb_submission(resourceSubmission);
        if(!resourceSubmissionReturned)return;
        if(resourceSubmission==kIOReturnSuccess){
            if(!zorn26_gpu_platform_captured_commanddb_status(captured))return;
            if(captured.bindingReturned && captured.bindingRaw==kIOReturnSuccess){
                rscReturned=zorn26_gpu_platform_rsc_controller_read_status(rsc,rscRaw);
                if(!rscReturned)return;
            }
        }
    }
    uint32_t empty=0;
    if(!__atomic_compare_exchange_n(&attempted,&empty,1u,false,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE))return;
    Hjt26Reason milestone={};
    if(wantManaged){
        ZornGen7RscManagedStatus26 actual;const bool copied=zorn26_gpu_platform_rsc_managed_status(actual);
        // Keep the actual completed aggregate off
        // the syscall stack;free only this plain CPU copy,never native owners.
        auto *snapshot=static_cast<ZornGen7RegistryStartupResult26 *>(IOMallocZero(sizeof(ZornGen7RegistryStartupResult26)));
        const bool details=snapshot && zorn26_gpu_platform_startup_result26(*snapshot);
        char text[512]{};
        if(details){
            const auto &o=*snapshot;
            snprintf(text,sizeof(text),"K80 domain: copied=1 gpucc=%u/%u graph=%u/%u/%u/%u/%u/%u list=%u/%u/%u/%d/%d hub=%u/%x ddr=%u/%x core=%u/%x cx=%u/%u/%u/%u/%u cc=%u/%x completion=%u/%u smmu=%u/%x maps=%u/%x cxon=%u/%u/%u/%d/%u/%u/%u/%llx power=%u/%u/%u/%u/%llx pm=%u/%x pstep=%u/%u bulk=%u/%u/%u/%d/%d probe=%u/%x/%u/%u/%x/%x/%x/%u/%u/%u/%u/%u/%u/%u gclk=%u/%x/%u/%u/%d/%u/%u/%u/%u/%u/%d/%u/%d/%u/%u/%u/%d/%d ahb=%u/%x timer=%u/%x/%u/%x/%u/%x/%u/%u/%u/%u girqm=%u/%x/%u/%u/%d/%u/%u/%u gobs=%x/%x/%x/%x/%u/%llx/%llx/%u/%u/%u acr=%u/%x/%x; PID1 EL0; GMU GPU off",
                o.gpuccPrefixReturned,o.gpuccPrefix.source_prefix_complete,
                o.clockGraphReturned,unsigned(o.clockGraph.assessment),o.clockGraph.hardware_constructed,o.clockGraph.namespace_records,o.clockGraph.cores_registered,o.clockGraph.cpu_graph_complete,
                o.clockListReturned,unsigned(o.clockList.assessment),o.clockList.source_return_available,o.clockList.source_return,o.clockList.entries_returned,
                o.hubMetadataReturned,unsigned(o.hubMetadataReturn),o.ddrMetadataReturned,unsigned(o.ddrMetadataReturn),o.coreInputsReturned,unsigned(o.coreInputsReturn),
                o.cxGdscProbeReturned,o.cxGdscProbe.attempted,o.cxGdscProbe.configuration_store_returned,o.cxGdscProbe.retain_update_returned,o.cxGdscProbe.native_prefix_returned,
                o.cxGdscCoreReturned,unsigned(o.cxGdscCoreReturn),o.cxCompletionReturned,o.cxCompletion.registered,o.smmuPowerReturned,unsigned(o.smmuPowerReturn),o.registerMappingsReturned,unsigned(o.registerMappingsReturn),
                o.probePrimaryReturned,unsigned(o.probePrimary.wait.assessment),o.probePrimary.wait.native_return_available,o.probePrimary.wait.native_return,
                unsigned(o.probePrimary.regulator.disposition),unsigned(o.probePrimary.regulator.domain),o.probePrimary.regulator.raw_status_available,static_cast<unsigned long long>(o.probePrimary.regulator.raw_status),
                o.nativeSmmuPowerReturned,unsigned(o.nativeSmmuPower.disposition),unsigned(o.nativeSmmuPower.domain),o.nativeSmmuPower.raw_status_available,static_cast<unsigned long long>(o.nativeSmmuPower.raw_status),o.smmuPmReturned,unsigned(o.smmuPmReturn),o.nativeSmmuPowerProgress.caller_phase,o.nativeSmmuPowerProgress.source_phase,
                o.nativeSmmuPowerProgress.bulk_assessment,o.nativeSmmuPowerProgress.prepare_assessment,o.nativeSmmuPowerProgress.enable_assessment,
                o.nativeSmmuPowerProgress.prepare_entries,o.nativeSmmuPowerProgress.enable_entries,
                o.domainProbeReturned,unsigned(o.domainProbeReturn),o.nativeSmmuProbe.ioBound,o.nativeSmmuProbe.identificationReads,
                o.nativeSmmuProbe.id0,o.nativeSmmuProbe.id1,o.nativeSmmuProbe.id2,o.nativeSmmuProbe.capabilitiesReady,
                o.nativeSmmuProbe.banks,o.nativeSmmuProbe.s2banks,o.nativeSmmuProbe.inputBits,o.nativeSmmuProbe.outputBits,o.nativeSmmuProbe.physicalBits,o.nativeSmmuProbe.registerShift,
                o.gmuColdClocksReturned,unsigned(o.gmuColdClocksReturn),unsigned(o.nativeGmuClockResult.assessment),o.nativeGmuClockResult.source_return_available,o.nativeGmuClockResult.source_return,o.nativeGmuClockResult.state_published,
                unsigned(o.nativeGmuClockResult.rdpm_assessment),o.nativeGmuClockResult.frequency_available,o.nativeGmuClockResult.frequency_hz,
                o.nativeGmuClockResult.gmu_return_available,o.nativeGmuClockResult.gmu_return,o.nativeGmuClockResult.hub_return_available,o.nativeGmuClockResult.hub_return,
                unsigned(o.nativeGmuClockResult.bulk_assessment),unsigned(o.nativeGmuClockResult.prepare_assessment),unsigned(o.nativeGmuClockResult.enable_assessment),o.nativeGmuClockResult.prepare_entries,o.nativeGmuClockResult.enable_entries,
                o.gmuAhbReturned,unsigned(o.gmuAhbReturn),o.cxTimerReturned,unsigned(o.cxTimerReturn),
                o.nativeCxTimerResult.reset_read_returned,o.nativeCxTimerResult.reset,o.nativeCxTimerResult.gx_read_returned,o.nativeCxTimerResult.gx,
                o.nativeCxTimerResult.operation_returned,o.nativeCxTimerResult.assessment,o.nativeCxTimerResult.samples,o.nativeCxTimerResult.seed_available,
                o.nativeGlobalSmmuIrqReturned,unsigned(o.nativeGlobalSmmuIrqReturn),o.nativeGlobalSmmuIrq.io_bound,o.nativeGlobalSmmuIrq.attach_returned,
                o.nativeGlobalSmmuIrq.attach_raw,o.nativeGlobalSmmuIrq.intid,o.nativeGlobalSmmuIrq.source,o.nativeGlobalSmmuIrq.registered_masked,
                o.nativeGlobalSmmuIrq.gic.readMask,o.nativeGlobalSmmuIrq.gic.control,o.nativeGlobalSmmuIrq.gic.priority,o.nativeGlobalSmmuIrq.gic.configuration,
                o.nativeGlobalSmmuIrq.gic.enabled,static_cast<unsigned long long>(o.nativeGlobalSmmuIrq.gic.requestedRoute),static_cast<unsigned long long>(o.nativeGlobalSmmuIrq.gic.route),
                o.nativeGlobalSmmuIrq.gic.group,o.nativeGlobalSmmuIrq.gic.modifier,o.nativeGlobalSmmuIrq.gic.requestedType,
                unsigned(o.nativeGlobalSmmuIrq.cfg_before_returned)|(unsigned(o.nativeGlobalSmmuIrq.cfg_write_returned)<<1)|(unsigned(o.nativeGlobalSmmuIrq.cfg_after_returned)<<2),
                o.nativeGlobalSmmuIrq.cfg_before,o.nativeGlobalSmmuIrq.cfg_after);
        }else{
            strlcpy(text,"K80 domain: unavailable; PID1 EL0; GMU GPU off",sizeof(text));
        }
        if(snapshot)IOFree(snapshot,sizeof(ZornGen7RegistryStartupResult26));
        hjt26_capture(&milestone,text,kZornPlatformRecordTrial);
    }else if(wantRsc){
        const auto &c=captured.source;const auto &b=boardResult;
        const unsigned bf=unsigned(b.setupReturned)|(unsigned(b.inputReturned)<<1)|(unsigned(b.preparationReturned)<<2);
        const unsigned cf=unsigned(c.intentReturned)|(unsigned(c.registryReturned)<<1)|(unsigned(c.constructionReturned)<<2)|
            (unsigned(c.captureReturned)<<3)|(unsigned(c.readIntentReturned)<<4)|(unsigned(c.mappingReturned)<<5)|
            (unsigned(c.mappingAccepted)<<6)|(unsigned(c.copyReturned)<<7)|(unsigned(c.decoderReturned)<<8)|
            (unsigned(c.headerObserved)<<9)|(unsigned(captured.readerReturned)<<10)|(unsigned(captured.bindingReturned)<<11)|
            (unsigned(captured.privateCaptureOrigin)<<12)|(unsigned(captured.dataReady)<<13);
        const unsigned rf=unsigned(rsc.operationReturned)|(unsigned(rsc.providerReturned)<<1)|(unsigned(rsc.providerOpened)<<2)|
            (unsigned(rsc.descriptorObserved)<<3)|(unsigned(rsc.mappingReturned)<<4)|(unsigned(rsc.mappingAccepted)<<5)|
            (unsigned(rsc.revisionRead)<<6)|(unsigned(rsc.configurationRead)<<7)|(unsigned(rsc.solverRead)<<8)|
            (unsigned(rsc.irqEnableRead)<<9)|(unsigned(rsc.irqStatusRead)<<10);
        char text[512]{};
        const int length=snprintf(text,sizeof(text),"K80 RSC: b=%x/%08x/%08x/%08x/%u sub=%u/%08x cf=%x in=%08x mk=%08x cp=%08x cl=%08x bd=%08x dc=%u v=%08x bytes=%llu dn=%llu r=%u/%08x rf=%x op=%08x p=%08x rev=%08x cfg=%08x sol=%08x ie=%08x is=%08x id=%u off=%x mt=%u nc=%u ch=%u n=%u am=%08x sr=%08x cr=%08x er=%08x busy=%08x; EL0 PID1; GPU not started",
            bf,unsigned(b.setupRaw),unsigned(b.inputRaw),unsigned(b.preparationRaw),unsigned(b.stage.phase),
            unsigned(resourceSubmissionReturned),unsigned(resourceSubmission),cf,unsigned(c.intentRaw),unsigned(c.constructionRaw),
            unsigned(c.captureRaw),unsigned(c.readIntentRaw),unsigned(captured.bindingRaw),c.decoderRaw,c.observedVersion,c.copiedBytes,c.entryCount,
            unsigned(rscReturned),unsigned(rscRaw),rf,unsigned(rsc.operationRaw),unsigned(rsc.providerRaw),rsc.revision,rsc.configuration,rsc.solver,
            rsc.irqEnable,rsc.irqStatus,rsc.drvId,rsc.tcsOffset,rsc.maximumTcs,rsc.commandsPerTcs,rsc.channelCount,rsc.tcsCount,
            rsc.activeMask,rsc.statusReadMask,rsc.controlReadMask,rsc.commandEnableReadMask,rsc.busyObservedMask);
        if(length<=0 || size_t(length)>=sizeof(text))return;
        hjt26_capture(&milestone,text,kZornPlatformRecordTrial);
    }else if(wantCommandDb){
        char text[384]{};const auto &c=commandDbResult;
        snprintf(text,sizeof(text),"K80 CommandDB observation: submit=%08x intent=%u/%08x reg=%u make=%u/%08x capture=%u/%08x claim=%u/%08x map=%u/%u copy=%u decoder=%u/%u hdr=%u ver=%08x bytes=%llu entries=%llu; EL0 PID1; GPU not started",
            unsigned(commandDbSubmission),c.intentReturned,unsigned(c.intentRaw),c.registryReturned,
            c.constructionReturned,unsigned(c.constructionRaw),c.captureReturned,unsigned(c.captureRaw),
            c.readIntentReturned,unsigned(c.readIntentRaw),c.mappingReturned,c.mappingAccepted,c.copyReturned,
            c.decoderReturned,c.decoderRaw,c.headerObserved,c.observedVersion,c.copiedBytes,c.entryCount);
        hjt26_capture(&milestone,text,kZornPlatformRecordTrial);
    }else if(wantBoard){
        char text[384]{};const auto &b=boardResult;const auto &s=b.stage;
        snprintf(text,sizeof(text),"K80 GPU board stage: setup=%08x tr=%u thread=%08x handle=%u ir=%u input=%08x pr=%u prep=%08x phase=%u br=%u board=%08x cr=%u clock=%08x xr=%u xo=%u; EL0 PID1; GPU not started",
            unsigned(b.setupRaw),b.threadReturned,unsigned(b.threadRaw),b.threadHandleReturned,
            b.inputReturned,unsigned(b.inputRaw),b.preparationReturned,unsigned(b.preparationRaw),unsigned(s.phase),
            s.boardConstructionReturned,unsigned(s.boardConstructionRaw),s.clocksReturned,unsigned(s.clocksRaw),s.xoReturned,s.xoCoreInitialized);
        hjt26_capture(&milestone,text,kZornPlatformRecordTrial);
    }else if(wantPresenter){
        char text[256]{};
        if(presenterResult.statusReturned){
            const auto &p=presenterResult.status;
            uint32_t patternFlags=0;uint64_t patternChecked=0;
            const auto patternRaw=ZornBootPresenterPatternResult26(&patternFlags,&patternChecked);
            snprintf(text,sizeof(text),"K80 CPU presenter actual returns: schedule=%08x statusReturned=1 submitted=%u handleReturned=%u creationReturned=%u creation=%08x refusal=%08x pattern=%08x flags=%x checked=%llu; EL0 PID1; physical display and GPU not proven",
                unsigned(presenterResult.scheduleRaw),p.submitted,p.threadHandleReturned,p.creationReturned,unsigned(p.creationRaw),unsigned(ZornBootPresenterRefusal26()),unsigned(patternRaw),patternFlags,patternChecked);
        } else {
            snprintf(text,sizeof(text),"K80 CPU presenter actual returns: schedule=%08x statusReturned=0; EL0 PID1; physical display and GPU not proven",unsigned(presenterResult.scheduleRaw));
        }
        hjt26_capture(&milestone,text,kZornPlatformRecordTrial);
    }else{
    hjt26_capture(&milestone,"K80 IOS26 PID1 entered BSD syscall from EL0; registered UFS rootdev matched; syscall completion and GPU not proven",kZornPlatformRecordTrial);
    }
    ZornUfsCore26::PlatformRecordObservation observation;
    const IOReturn raw=ZornUfsCore26::persistPlatformRecordOnce(milestone.record,observation);
    IOLog("K80 actual PID1-EL0 record: raw=%08x write-returned=%u readback-returned=%u matched=%u\n",raw,
        observation.writeReturned,observation.readbackReturned,observation.readbackMatched);
    if(raw!=kIOReturnSuccess)panic("K80 PID1-EL0 observation storage failed;resources retained;no retry");
}
