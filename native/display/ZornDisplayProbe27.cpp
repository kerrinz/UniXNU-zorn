// SPDX-License-Identifier: BSD-2-Clause-Patent
// Redmi K80 (zorn) iPadOS 27 (24A446) GopFramebuffer board probe.
// Wires official UniXNU drivers/GopFramebuffer/NativeLegacyDisplay.cpp
// (CPU-only GOP scanout for Milestone 3) with zero dependencies on other
// device repositories.
#include "OriginalLegacyFramebufferABI.h"
#include <IOKit/IODeviceMemory.h>
#include <IOKit/IODeviceTreeSupport.h>
#include <IOKit/IOLib.h>
#include <IOKit/IOMemoryDescriptor.h>
#include <IOKit/IOPlatformExpert.h>
#include <IOKit/IOService.h>
#include <IOKit/IOUserClient.h>
#include <kern/task.h>
#include <libkern/c++/OSArray.h>
#include <libkern/c++/OSData.h>
#include <libkern/c++/OSDictionary.h>
#include <libkern/c++/OSMetaClass.h>
#include <libkern/c++/OSNumber.h>
#include <libkern/c++/OSString.h>
#include <libkern/libkern.h>
#include <mach/kmod.h>
#include <pexpert/pexpert.h>
#include <sys/proc.h>

extern "C" {
extern kmod_info_t g_kernel_kmod_info;
kern_return_t OSKextLoadKextWithIdentifier(const char *identifier);
void native_legacy_display_static_init(void) __asm__("__GLOBAL__sub_I_NativeLegacyDisplay.cpp");
IOService *native_legacy_display_allocate(void);
void zorn_keystore_state_probe27(void);
void zorn_hid_probe27(void);
extern "C" void zorn_wifi_probe27(void) __attribute__((weak_import));
extern "C" void zorn_usb_probe27(void) __attribute__((weak_import));
extern "C" void zorn_bt_probe27(void) __attribute__((weak_import));
extern "C" void zorn_audio_probe27(void) __attribute__((weak_import));
void zorn_dpu27_init(void);
void zorn_bl27_init(void);

// Original IOSurface helpers bound via scripts/policies/ipados-27.0.1-24A446/legacy-display-24A446.json.
IOMemoryDescriptor *native_legacy_surface_descriptor(OSObject *surface);
OSObject *native_legacy_surface_create(OSObject *root, void *task, OSDictionary *properties);
IOReturn native_legacy_surface_allocate(OSObject *surface);
uint64_t native_legacy_surface_width(OSObject *surface);
uint64_t native_legacy_surface_height(OSObject *surface);
uint64_t native_legacy_surface_stride(OSObject *surface);
uint32_t native_legacy_surface_format(OSObject *surface);
uint32_t native_legacy_surface_planes(OSObject *surface);

volatile uint32_t native_legacy_stage;
volatile int native_legacy_meta_status = -1;
volatile uint32_t native_legacy_init_result;
volatile uint32_t native_legacy_start_result;
volatile uint32_t native_legacy_probe_match;
volatile uint32_t native_legacy_parent_match;
volatile uint32_t native_legacy_object_size;
volatile uint32_t native_legacy_released;
volatile uint64_t native_legacy_object;
volatile uint64_t native_legacy_nub;
volatile int native_legacy_surface_status = -1;
volatile uint32_t native_legacy_surface_found;
volatile uint64_t native_legacy_video_base;
volatile uint64_t native_legacy_video_bytes;
volatile uint64_t native_legacy_gop_map;
volatile uint64_t native_legacy_gop_virtual;
volatile uint64_t native_legacy_gop_physical;
volatile uint64_t native_legacy_gop_bytes;
volatile uint32_t native_legacy_gop_width;
volatile uint32_t native_legacy_gop_height;
volatile uint32_t native_legacy_registration_calls;
volatile uint32_t native_legacy_dt_attached;
volatile uint32_t native_legacy_pm_stage;
volatile uint32_t native_legacy_pm_calls;
volatile int native_legacy_pm_status = -1;
volatile uint32_t native_legacy_pm_ordinal;
volatile uint32_t native_legacy_swap_accepted;
volatile uint32_t native_legacy_swap_rejected;
volatile uint32_t native_legacy_swap_last_reason;
volatile uint32_t native_legacy_transfer_calls;
volatile int native_legacy_transfer_status = -1;
volatile uint64_t native_legacy_transfer_bytes;
volatile uint32_t native_legacy_retirement_calls;
volatile uint32_t native_legacy_client_calls;
volatile uint32_t native_legacy_client_type;
volatile int native_legacy_client_pid;
volatile int native_legacy_client_status = -1;
volatile uint64_t native_legacy_client_object;
volatile uint32_t native_legacy_gpu_fallbacks;
volatile uint32_t native_legacy_gpu_last_status;
volatile uint32_t native_legacy_frame_count;
volatile uint32_t native_legacy_vsync_calls;
volatile uint32_t native_legacy_vsync_hz;
}

namespace {
IOService *gPendingLegacyDisplay;
IOService *gActiveLegacyDisplay;
IOService *gActiveGOPNub;
IORegistryEntry *gUnitScaleChosen;
bool gUnitScaleAdded;
bool gUnitRotationAdded;

bool videoGeometryValid(const PE_Video &video) {
    return video.v_baseAddr && video.v_width && video.v_height && video.v_depth == 32 &&
           !video.v_rotate && video.v_width <= 16384 && video.v_height <= 16384 &&
           video.v_rowBytes >= video.v_width * 4 &&
           video.v_rowBytes <= UINT64_MAX / video.v_height;
}

void finishUnitScalePolicy(bool keep) {
    if (gUnitScaleChosen && !keep) {
        if (gUnitScaleAdded) {
            gUnitScaleChosen->removeProperty("display-scale");
        }
        if (gUnitRotationAdded) {
            gUnitScaleChosen->removeProperty("display-rotation");
        }
    }
    OSSafeReleaseNULL(gUnitScaleChosen);
    gUnitScaleAdded = false;
    gUnitRotationAdded = false;
}

bool publishOrMatchWord(IORegistryEntry *entry, const char *key, uint32_t value, bool &added) {
    OSObject *previous = entry->getProperty(key);
    if (previous) {
        OSData *data = OSDynamicCast(OSData, previous);
        uint32_t word = 0;
        if (!data || data->getLength() != sizeof(word)) {
            return false;
        }
        memcpy(&word, data->getBytesNoCopy(), sizeof(word));
        return word == value;
    }
    OSData *data = OSData::withBytes(&value, sizeof(value));
    const bool result = data && entry->setProperty(key, data);
    OSSafeReleaseNULL(data);
    added = result;
    return result;
}
}  // namespace

extern "C" {

OSObject *native_legacy_default_surface_create(OSObject *root, uint32_t width, uint32_t height) {
    if (!root || !width || !height || width > 16384 || height > 16384) {
        return nullptr;
    }
    const uint64_t stride = (static_cast<uint64_t>(width) * 4 + 127) & ~uint64_t(127);
    const uint64_t bytes = (stride * height + 16383) & ~uint64_t(16383);
    OSDictionary *properties = OSDictionary::withCapacity(6);
    if (!properties) {
        return nullptr;
    }
    const char *keys[] = {
        "IOSurfaceWidth",
        "IOSurfaceHeight",
        "IOSurfaceBytesPerRow",
        "IOSurfaceBytesPerElement",
        "IOSurfacePixelFormat",
        "IOSurfaceAllocSize",
    };
    const uint64_t values[] = {width, height, stride, 4, 0x42475241, bytes};
    bool valid = true;
    for (unsigned i = 0; i < 6 && valid; ++i) {
        OSNumber *number = OSNumber::withNumber(values[i], 64);
        valid = number && properties->setObject(keys[i], number);
        OSSafeReleaseNULL(number);
    }
    OSObject *surface = valid ? native_legacy_surface_create(root, nullptr, properties) : nullptr;
    properties->release();
    if (!surface) {
        printf("[ZORN27] display default_surface=0x0 status=0x%x valid=0 %ux%u stride=%llu bytes=%llu\n",
               static_cast<unsigned>(kIOReturnNoMemory), width, height,
               static_cast<unsigned long long>(stride), static_cast<unsigned long long>(bytes));
        return nullptr;
    }
    const IOReturn status = native_legacy_surface_allocate(surface);
    IOMemoryDescriptor *memory = native_legacy_surface_descriptor(surface);
    valid = status == kIOReturnSuccess && memory && memory->getLength() >= bytes &&
            native_legacy_surface_width(surface) == width &&
            native_legacy_surface_height(surface) == height &&
            native_legacy_surface_stride(surface) == stride &&
            native_legacy_surface_format(surface) == 0x42475241 &&
            native_legacy_surface_planes(surface) == 0;
    printf("[ZORN27] display default_surface=%p status=0x%x valid=%u %ux%u stride=%llu bytes=%llu\n",
           surface, static_cast<unsigned>(status), valid ? 1u : 0u, width, height,
           static_cast<unsigned long long>(stride), static_cast<unsigned long long>(bytes));
    if (!valid) {
        surface->release();
        return nullptr;
    }
    return surface;
}

uint64_t native_legacy_surface_allocation(OSObject *surface) {
    IOMemoryDescriptor *memory = native_legacy_surface_descriptor(surface);
    return memory ? memory->getLength() : 0;
}

__attribute__((noreturn, noinline)) void native_legacy_backend_guard(unsigned slot, void *object, void *caller) {
    (void)object;
    panic("ZornDisplay27: leaf=%u caller=%llx stage=%u PM=%u acc=%u rej=%u copy=0x%x bytes=%llu",
          slot, static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(caller)),
          native_legacy_stage, native_legacy_pm_stage,
          native_legacy_swap_accepted, native_legacy_swap_rejected,
          static_cast<unsigned>(native_legacy_transfer_status),
          static_cast<unsigned long long>(native_legacy_transfer_bytes));
}

bool native_legacy_gop_mapping_observed(IOService *object, IOMemoryMap *mapping, uint32_t width, uint32_t height) {
    if (reinterpret_cast<uintptr_t>(object) != native_legacy_object) {
        panic("ZornDisplay27: wrong mapping owner");
    }
    if (!mapping) {
        printf("[ZORN27] display gop_map=null %ux%u\n", width, height);
        return false;
    }
    native_legacy_gop_map = reinterpret_cast<uintptr_t>(mapping);
    native_legacy_gop_virtual = mapping->getVirtualAddress();
    native_legacy_gop_physical = mapping->getPhysicalAddress();
    native_legacy_gop_bytes = mapping->getLength();
    native_legacy_gop_width = width;
    native_legacy_gop_height = height;
    printf("[ZORN27] display gop_map pa=0x%llx va=0x%llx bytes=0x%llx %ux%u\n",
           static_cast<unsigned long long>(native_legacy_gop_physical),
           static_cast<unsigned long long>(native_legacy_gop_virtual),
           static_cast<unsigned long long>(native_legacy_gop_bytes),
           width, height);

    unsigned enabled = 0;
    PE_parse_boot_argn("offline-legacy-unit-scale", &enabled, sizeof(enabled));
    if (!enabled) {
        return true;
    }
    unsigned phase = 0;
    PE_parse_boot_argn("offline-legacy-phase", &phase, sizeof(phase));
    PE_Video video = {};
    if (enabled < 1 || enabled > 3 || phase != 4 || gUnitScaleChosen || PE_current_console(&video) ||
        video.v_width != width || video.v_height != height || video.v_rotate ||
        mapping->getPhysicalAddress() != video.v_baseAddr) {
        return false;
    }
    gUnitScaleChosen = IORegistryEntry::fromPath("/chosen", gIODTPlane);
    if (!gUnitScaleChosen ||
        !publishOrMatchWord(gUnitScaleChosen, "display-scale", enabled, gUnitScaleAdded) ||
        !publishOrMatchWord(gUnitScaleChosen, "display-rotation", static_cast<uint32_t>(video.v_rotate), gUnitRotationAdded)) {
        finishUnitScalePolicy(false);
        return false;
    }
    return true;
}

void native_legacy_registration_observed(IOService *display) {
    const uint32_t calls = __atomic_add_fetch(&native_legacy_registration_calls, 1u, __ATOMIC_RELAXED);
    printf("[ZORN27] display registered calls=%u state=0x%x\n",
           calls, display ? static_cast<unsigned>(display->getState()) : 0u);
}

void native_legacy_swap_stage(unsigned stage) {
    (void)stage;
}

void native_legacy_client_enter(task_t task, uint32_t type) {
    __atomic_add_fetch(&native_legacy_client_calls, 1u, __ATOMIC_RELAXED);
    native_legacy_client_type = type;
    native_legacy_client_pid = task ? proc_pid(static_cast<proc_t>(get_bsdtask_info(task))) : 0;
}

void native_legacy_client_observed(IOReturn status, IOUserClient *client) {
    native_legacy_client_status = status;
    native_legacy_client_object = reinterpret_cast<uintptr_t>(client);
    if (native_legacy_client_calls <= 8u) {
        printf("[ZORN27] display client pid=%d type=%u status=0x%x obj=%p\n",
               native_legacy_client_pid, native_legacy_client_type,
               static_cast<unsigned>(status), client);
    }
}

void native_legacy_pm_observed(unsigned stage, IOReturn status, unsigned long ordinal) {
    native_legacy_pm_stage = stage;
    native_legacy_pm_status = status;
    native_legacy_pm_ordinal = static_cast<uint32_t>(ordinal);
    __atomic_add_fetch(&native_legacy_pm_calls, 1u, __ATOMIC_RELAXED);
}

void native_legacy_frame_observed(unsigned kind, uint64_t count, uint64_t minx, uint64_t miny, uint64_t maxx, uint64_t maxy) {
    const uint32_t n = __atomic_fetch_add(&native_legacy_frame_count, 1u, __ATOMIC_RELAXED);
    if (n < 8u) {
        printf("[ZORN27] display frame=%u kind=%u lit=%llu (%llu,%llu)-(%llu,%llu)\n",
               n, kind, static_cast<unsigned long long>(count),
               static_cast<unsigned long long>(minx), static_cast<unsigned long long>(miny),
               static_cast<unsigned long long>(maxx), static_cast<unsigned long long>(maxy));
    }
}

void native_legacy_frame_colors_observed(const uint32_t *colors, const uint64_t *counts, uint64_t other) {
    (void)colors;
    (void)counts;
    (void)other;
}

void native_legacy_swap_validation_observed(bool accepted, unsigned reason, const void *request, const void *surface) {
    (void)request;
    (void)surface;
    uint32_t n;
    if (accepted) {
        n = __atomic_add_fetch(&native_legacy_swap_accepted, 1u, __ATOMIC_RELAXED);
    } else {
        n = __atomic_add_fetch(&native_legacy_swap_rejected, 1u, __ATOMIC_RELAXED);
    }
    native_legacy_swap_last_reason = reason;
    if (n <= 8u || (n % 60u) == 0u) {
        printf("[ZORN27] display swap %s=%u reason=%u\n", accepted ? "acc" : "rej", n, reason);
    }
}

void native_legacy_surface_rejected(uint64_t width, uint64_t height, uint32_t format, uint32_t planes,
                                    uint64_t stride, uint64_t allocation, uint64_t bytes) {
    printf("[ZORN27] display reject %llux%llu fmt=0x%x planes=%u stride=%llu alloc=%llu desc=%llu\n",
           static_cast<unsigned long long>(width), static_cast<unsigned long long>(height),
           format, planes, static_cast<unsigned long long>(stride),
           static_cast<unsigned long long>(allocation), static_cast<unsigned long long>(bytes));
}

bool native_legacy_prepare_scanout(void) {
    // Keep USB CDC live console intact during Milestone 3 verification.
    return true;
}

void native_legacy_transfer_observed(IOReturn status, const void *request, uint64_t bytes) {
    (void)request;
    const uint32_t n = __atomic_add_fetch(&native_legacy_transfer_calls, 1u, __ATOMIC_RELAXED);
    native_legacy_transfer_status = status;
    native_legacy_transfer_bytes = bytes;
    if (n <= 8u || (n % 60u) == 0u) {
        printf("[ZORN27] display xfer=%u status=0x%x bytes=%llu\n",
               n, static_cast<unsigned>(status), static_cast<unsigned long long>(bytes));
    }
}

void native_legacy_copy_timing_observed(uint64_t ticks, uint64_t bytes) {
    (void)ticks;
    (void)bytes;
}

void native_legacy_retirement_observed(IOService *display) {
    (void)display;
    __atomic_add_fetch(&native_legacy_retirement_calls, 1u, __ATOMIC_RELAXED);
}

bool native_legacy_gpu_offer(void *display, IOMemoryDescriptor *memory, uint64_t stride,
                             uint32_t width, uint32_t height, uint32_t format) {
    // CPU-only scanout for Milestone 3.
    (void)display;
    (void)memory;
    (void)stride;
    (void)width;
    (void)height;
    (void)format;
    return false;
}

void native_legacy_gpu_fallback_observed(int status) {
    native_legacy_gpu_last_status = static_cast<uint32_t>(status);
    __atomic_add_fetch(&native_legacy_gpu_fallbacks, 1u, __ATOMIC_RELAXED);
}

void native_legacy_vsync_observed(unsigned event, unsigned hz) {
    (void)event;
    __atomic_add_fetch(&native_legacy_vsync_calls, 1u, __ATOMIC_RELAXED);
    native_legacy_vsync_hz = hz;
}

// Optional GPU/DPU/UFS/trace hooks declared weak_import in NativeLegacyDisplay.cpp;
// the static arm64e.kernel link requires concrete non-weak definitions
// (avoids weak-def-coalesce chained fixups refused by XnuPrelink).
__attribute__((weak, visibility("hidden"))) bool native_adreno_both_rings_fences(uint32_t *r0_sub, uint32_t *r0_hw,
                                     uint32_t *r1_sub, uint32_t *r1_hw) {
    (void)r0_sub;
    (void)r0_hw;
    (void)r1_sub;
    (void)r1_hw;
    return false;
}

__attribute__((weak, visibility("hidden"))) bool native_adreno_fences(uint32_t *submitted, uint32_t *retired) {
    (void)submitted;
    (void)retired;
    return false;
}

__attribute__((weak, visibility("hidden"))) bool native_adreno_fences_detail(uint32_t *a, uint32_t *b, uint32_t *c) {
    (void)a;
    (void)b;
    (void)c;
    return false;
}

__attribute__((weak, visibility("hidden"))) bool native_adreno_surface_fence(uint64_t first_pa, uint64_t mid_pa,
                                 uint64_t last_pa, void *info) {
    (void)first_pa;
    (void)mid_pa;
    (void)last_pa;
    (void)info;
    return false;
}

__attribute__((weak, visibility("hidden"))) void native_adreno_register_display_wake(void (*cb)(void *ctx), void *ctx) {
    (void)cb;
    (void)ctx;
}

__attribute__((weak, visibility("hidden"))) void native_adreno_arm_display_watch(uint32_t r0Target, uint32_t r1Target,
                                     uint32_t globalTarget, bool useSurface) {
    (void)r0Target;
    (void)r1Target;
    (void)globalTarget;
    (void)useSurface;
}

__attribute__((weak, visibility("hidden"))) void native_adreno_disarm_display_watch(void) {}

__attribute__((weak, visibility("hidden"))) bool native_adreno_ring_done_lockfree(uint32_t ring_done[2], uint32_t *recovery_epoch) {
    (void)ring_done;
    (void)recovery_epoch;
    return false;
}

__attribute__((weak, visibility("hidden"))) void native_adreno_scanout_released(void) {}

__attribute__((weak, visibility("hidden"))) int native_gpu_trace_enabled(void) {
    return 0;
}

__attribute__((weak, visibility("hidden"))) void native_gpu_trace_record(uint32_t event, uint32_t pid,
                             const uint64_t *values, uint32_t count) {
    (void)event;
    (void)pid;
    (void)values;
    (void)count;
}

void sheng_gpu_note_display_wait(void) {}

int sheng_dpu_vblank_register(void (*cb)(void *), void *ctx) {
    (void)cb;
    (void)ctx;
    return -1;
}

void sheng_dpu_vblank_arm(bool enable) {
    (void)enable;
}

uint64_t sheng_dpu_vblank_last_abs(void) {
    return 0;
}

void sheng_display_standby_notify(bool off) {
    (void)off;
}

bool sheng_display_standby_mmio_ready(void) { return true; }

bool sheng_display_standby_wait_awake(void) { return true; }

__attribute__((weak, visibility("hidden"))) bool native_gop_gpu_withdraw(IOService *presenter, void *display) {
    (void)presenter;
    (void)display;
    return false;
}

// Additional optional hooks added in newer upstream GopFramebuffer commits.
bool native_dpu_ubwc_ready(void) {
    return false;
}

void native_dpu_set_scanout_slot(unsigned slot, uint64_t physical) {
    (void)slot;
    (void)physical;
}

bool native_dpu_retain_ubwc_companion(uint64_t anchor_pa, IOMemoryDescriptor **out_comp,
                                      uint32_t *out_total_bytes, uint32_t *out_meta_offset,
                                      uint32_t *out_meta_pitch, uint32_t *out_flags) {
    (void)anchor_pa;
    (void)out_comp;
    (void)out_total_bytes;
    (void)out_meta_offset;
    (void)out_meta_pitch;
    (void)out_flags;
    return false;
}

bool native_dpu_query_ubwc_surface(uint64_t anchor_pa, uint32_t *out_total_bytes,
                                   uint32_t *out_meta_offset, uint32_t *out_meta_pitch,
                                   uint32_t *out_flags) {
    (void)anchor_pa;
    (void)out_total_bytes;
    (void)out_meta_offset;
    (void)out_meta_pitch;
    (void)out_flags;
    return false;
}

bool native_dpu_ubwc_companion_matches(uint64_t anchor_pa, const IOMemoryDescriptor *comp_desc,
                                       bool cur_active) {
    (void)anchor_pa;
    return !cur_active && !comp_desc;
}

OSObject *native_legacy_surface_copy_value(OSObject *surface, const char *key, uint32_t *seed) {
    (void)surface;
    (void)key;
    (void)seed;
    return nullptr;
}

IOReturn sheng_backlight_set_level(int32_t level_q16) {
    (void)level_q16;
    return kIOReturnUnsupported;
}

IOReturn qcom_dsi_backlight_set_nits(int32_t nits_q16) {
    (void)nits_q16;
    return kIOReturnUnsupported;
}

void native_legacy_display_probe(void) {
    if (native_legacy_stage) {
        return;
    }
    native_legacy_stage = 1;
    void *handle = OSMetaClass::preModLoad(g_kernel_kmod_info.name);
    if (!handle) {
        printf("[ZORN27] display probe failed: preModLoad stage=%u\n", native_legacy_stage);
        return;
    }
    native_legacy_display_static_init();
    native_legacy_meta_status = OSMetaClass::postModLoad(handle);
    if (native_legacy_meta_status) {
        printf("[ZORN27] display probe failed: postModLoad stage=%u meta=0x%x\n",
               native_legacy_stage, static_cast<unsigned>(native_legacy_meta_status));
        return;
    }

    PE_Video video = {};
    const int videoRc = PE_current_console(&video);
    printf("[ZORN27] display video rc=%d base=0x%llx %lux%lu row=%lu depth=%lu rot=%u disp=%lu\n",
           videoRc,
           static_cast<unsigned long long>(video.v_baseAddr),
           video.v_width, video.v_height, video.v_rowBytes,
           video.v_depth, static_cast<unsigned>(video.v_rotate), video.v_display);

    native_legacy_stage = 2;
    if (videoRc || !videoGeometryValid(video)) {
        printf("[ZORN27] display probe failed: invalid video stage=%u rc=%d\n", native_legacy_stage, videoRc);
        return;
    }

    IOService *display = native_legacy_display_allocate();
    native_legacy_object = reinterpret_cast<uintptr_t>(display);
    if (!display) {
        printf("[ZORN27] display probe failed: alloc stage=%u\n", native_legacy_stage);
        return;
    }

    native_legacy_object_size = display->getMetaClass()->getClassSize();
    native_legacy_parent_match = (display->metaCast("IOMobileFramebufferLegacy") &&
                                  display->metaCast("IOMobileFramebuffer") &&
                                  display->metaCast("IOService")) ? 1u : 0u;
    native_legacy_stage = 3;
    native_legacy_init_result = display->init() ? 1u : 0u;

    unsigned phase = 1;
    PE_parse_boot_argn("offline-legacy-phase", &phase, sizeof(phase));
    if (native_legacy_init_result && (phase == 2 || phase == 3 || phase == 4)) {
        gPendingLegacyDisplay = display;
        printf("[ZORN27] display init ok size=0x%x parent=%u phase=%u\n",
               native_legacy_object_size, native_legacy_parent_match, phase);
        return;
    }

    native_legacy_stage = 7;
    display->release();
    native_legacy_released = 1;
    native_legacy_stage = 8;
    printf("[ZORN27] display probe done stage=%u meta=%d init=%u parent=%u\n",
           native_legacy_stage, native_legacy_meta_status, native_legacy_init_result, native_legacy_parent_match);
}

void native_legacy_display_late_probe(void) {
    zorn_keystore_state_probe27();
    zorn_hid_probe27();
    if (&zorn_wifi_probe27) {
        zorn_wifi_probe27();
    }
    if (&zorn_bt_probe27) zorn_bt_probe27();
    if (&zorn_usb_probe27) zorn_usb_probe27();
    if (&zorn_audio_probe27) {
        zorn_audio_probe27();
    }

    IOService *display = gPendingLegacyDisplay;
    if (!display) {
        return;
    }
    gPendingLegacyDisplay = nullptr;

    native_legacy_surface_status = OSKextLoadKextWithIdentifier("com.apple.iokit.IOSurface");
    OSDictionary *matching = IOService::nameMatching("IOCoreSurfaceRoot");
    IOService *surface = matching ? IOService::waitForMatchingService(matching, 5000000000ULL) : nullptr;
    native_legacy_surface_found = (surface != nullptr) ? 1u : 0u;
    OSSafeReleaseNULL(surface);
    OSSafeReleaseNULL(matching);

    PE_Video video = {};
    const int videoRc = PE_current_console(&video);
    if (!native_legacy_surface_status && native_legacy_surface_found && !videoRc && videoGeometryValid(video)) {
        native_legacy_video_base = video.v_baseAddr;
        native_legacy_video_bytes = video.v_rowBytes * video.v_height;
        native_legacy_stage = 4;

        IOService *nub = new IOService;
        native_legacy_nub = reinterpret_cast<uintptr_t>(nub);
        bool nubAttached = false;
        bool nubStarted = false;
        bool dtAttached = false;
        bool attached = false;
        bool started = false;
        IORegistryEntry *displayTreeParent = nullptr;
        IOService *parent = IOService::getResourceService();
        IODeviceMemory *memory = IODeviceMemory::withRange(video.v_baseAddr, native_legacy_video_bytes);
        OSArray *ranges = OSArray::withCapacity(1);

        if (nub && memory && ranges && parent && nub->init()) {
            ranges->setObject(memory);
            nub->setDeviceMemory(ranges);
            nub->setName("ZornGOPFramebuffer");
            nubAttached = nub->attach(parent);
            if (nubAttached) {
                nubStarted = nub->start(parent);
            }
            if (nubStarted) {
                unsigned phase = 0;
                PE_parse_boot_argn("offline-legacy-phase", &phase, sizeof(phase));
                if (phase == 4) {
                    displayTreeParent = IORegistryEntry::fromPath("/arm-io", gIODTPlane);
                    const char type[] = "display-subsystem";
                    OSData *data = OSData::withBytes(type, sizeof(type));
                    if (displayTreeParent && data && nub->setProperty("device_type", data)) {
                        nub->setName("gop-display", gIODTPlane);
                        dtAttached = nub->attachToParent(displayTreeParent, gIODTPlane);
                    }
                    OSSafeReleaseNULL(data);
                    native_legacy_dt_attached = dtAttached ? 1u : 0u;
                }
                SInt32 score = 0;
                native_legacy_probe_match = ((phase != 4 || dtAttached) && display->probe(nub, &score) == display) ? 1u : 0u;
                if (native_legacy_probe_match) {
                    attached = display->attach(nub);
                }
                if (attached) {
                    zorn_dpu27_init();
                    zorn_bl27_init();
                    native_legacy_stage = 5;
                    started = display->start(nub);
                    native_legacy_start_result = started ? 1u : 0u;
                }
                if (started && phase == 4) {
                    gActiveLegacyDisplay = display;
                    gActiveGOPNub = nub;
                    native_legacy_stage = 10;
                    finishUnitScalePolicy(true);
                    OSSafeReleaseNULL(memory);
                    OSSafeReleaseNULL(ranges);
                    OSSafeReleaseNULL(displayTreeParent);
                    printf("[ZORN27] display ready stage=10 reg=%u pm=%u/%d gop=0x%llx %lux%lu\n",
                           native_legacy_registration_calls, native_legacy_pm_stage, native_legacy_pm_status,
                           static_cast<unsigned long long>(native_legacy_gop_physical),
                           video.v_width, video.v_height);
                    return;
                }
            }
        }

        native_legacy_stage = 6;
        finishUnitScalePolicy(false);
        if (started) {
            display->stop(nub);
        }
        if (attached) {
            display->detach(nub);
        }
        if (dtAttached) {
            nub->detachFromParent(displayTreeParent, gIODTPlane);
        }
        if (nubStarted) {
            nub->stop(parent);
        }
        if (nubAttached) {
            nub->detach(parent);
        }
        OSSafeReleaseNULL(ranges);
        OSSafeReleaseNULL(memory);
        OSSafeReleaseNULL(nub);
        OSSafeReleaseNULL(displayTreeParent);
    }

    native_legacy_stage = 7;
    display->release();
    native_legacy_released = 1;
    native_legacy_stage = 8;
    printf("[ZORN27] display failed stage=%u meta=%d init=%u surface_rc=0x%x surface_found=%u dt=%u probe=%u start=%u\n",
           native_legacy_stage, native_legacy_meta_status, native_legacy_init_result,
           static_cast<unsigned>(native_legacy_surface_status), native_legacy_surface_found,
           native_legacy_dt_attached, native_legacy_probe_match, native_legacy_start_result);
}

}  // extern "C"
