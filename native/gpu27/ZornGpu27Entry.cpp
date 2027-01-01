// SPDX-License-Identifier: BSD-2-Clause-Patent
// Redmi K80 (zorn, SM8650 / Adreno 750 0x43051401) iOS 27 kernel GPU bring-up entry.
#include <IOKit/IOBufferMemoryDescriptor.h>
#include <IOKit/IODeviceMemory.h>
#include <IOKit/IOLib.h>
#include <IOKit/IOMemoryDescriptor.h>
#include <IOKit/IOPlatformExpert.h>
#include <IOKit/IOService.h>
#include <kern/clock.h>
#include <kern/thread.h>
#include <libkern/c++/OSDictionary.h>
#include <libkern/c++/OSNumber.h>
#include <libkern/c++/OSSharedPtr.h>
#include <libkern/c++/OSString.h>
#include <mach/vm_param.h>
#include <pexpert/pexpert.h>
#include <stdint.h>
#include <string.h>

extern "C" int printf(const char *fmt, ...);
extern "C" void flush_dcache64(addr64_t addr, unsigned count, int phys);

static inline uint32_t read32(uintptr_t base, size_t offset) {
    return *reinterpret_cast<const volatile uint32_t *>(base + offset);
}

static inline void write32(uintptr_t base, size_t offset, uint32_t value) {
    *reinterpret_cast<volatile uint32_t *>(base + offset) = value;
}

// Optional DPU/UBWC companion weak stubs (unused on GOP scanout path).
extern "C" {
volatile uint32_t opd2404_smmu_observe_diag[15];
volatile uint32_t pad_smmu_large_stats[4];
volatile uint32_t pad_slab_pool_stats[8];
uint64_t opd2404_cache_ranges[4];
uint64_t opd2404_read_worker[2];
uint64_t opd2404_snooped_imports[3];
uint64_t opd2404_read_clean_bytes[2];
uint64_t opd2404_private_noncoh[2];
void padInitA750SlabPool(void) {}
void opd2404_prepare_read_worker(void) {}

__attribute__((weak, visibility("hidden"))) volatile uint64_t armcpu_wdt_gpu_reset_cnt = 0;
__attribute__((weak, visibility("hidden"))) int boot_log_export_put(const char *, const void *, size_t) { return 0; }
__attribute__((weak, visibility("hidden"))) void iokit_physical_descriptor_close_notify(IOMemoryDescriptor *) {}
__attribute__((weak, visibility("hidden"))) IOReturn native_gop_handoff_call(uint32_t, task_t, const void *, size_t, void *, size_t) { return kIOReturnUnsupported; }
__attribute__((weak, visibility("hidden"))) IOMemoryDescriptor *native_gop_handoff_memory(void) { return nullptr; }
__attribute__((weak, visibility("hidden"))) uint32_t native_pmap_user_mappings(uint64_t, uint64_t, void *, uint32_t) { return 0; }
__attribute__((weak, visibility("hidden"))) void sheng_sched_note_gpu_client_thread(void *, uint32_t) {}
uint32_t opd2404_direct_latches = 0;
uint32_t opd2404_display_cadence[11] = {};
int opd2404_gpu_bcl = 0;
int opd2404_gpu_display_wake = 0;
int opd2404_gpu_ifpc_pause = 0;
int opd2404_gpu_max_level = 0;
int opd2404_gpu_measured_bw = 0;
int opd2404_gpu_min_level = 0;
uint32_t opd2404_import_read_snoops = 0;
uint32_t opd2404_import_rw_pin_snoops = 0;
volatile int32_t opd2404_thermal_now[8] = {};
void opd2404_note_gpu_cleaned_import(uint64_t, size_t) {}
bool opd2404_consume_gpu_cleaned_import(uint64_t, size_t) { return false; }
bool opd2404_note_ubwc_surface(uint64_t, uint32_t, uint32_t, uint32_t, uint32_t) { return false; }
bool opd2404_note_ubwc_companion(uint64_t, IOMemoryDescriptor *, uint32_t, uint32_t, uint32_t, uint32_t) { return false; }
void opd2404_clear_ubwc_surface(uint64_t) {}
void opd2404_clear_ubwc_by_companion(IOMemoryDescriptor *) {}
bool opd2404_query_ubwc_surface(uint64_t, uint32_t *, uint32_t *, uint32_t *, uint32_t *) { return false; }
bool opd2404_retain_ubwc_companion(uint64_t, IOMemoryDescriptor **, uint32_t *, uint32_t *, uint32_t *, uint32_t *) { return false; }
bool opd2404_ubwc_companion_matches(uint64_t, const IOMemoryDescriptor *, bool) { return false; }
void opd2404_set_dpu_scanout_slot(unsigned, uint64_t) {}
bool opd2404_is_dpu_scanout_surface(uint64_t) { return false; }
}

#include "PadA750ClockObserve.inc"
#include "PadA750SmmuObserve.inc"
#include "PadA750GmuClocks.inc"
#include "PadA750GmuDma.inc"
#include "PadA750GmuFirmware.inc"
#include "PadA750GpuDma.inc"
#include "PadA750Scm.inc"
#include "PadA750Cp.inc"
#include "PadA750Zap.inc"
#include "PadA750Bo.inc"
#include "PadA750ClientVm.inc"
static void padWriteGpuHangTrace(uint32_t) {}
#include "PadA750Graphics.inc"
#include "PadA750HfiStartup.inc"
#include "PadA750RpmhObserve.inc"

extern "C" uint32_t native_gpu_addon_stage __attribute__((weak));
extern "C" int native_gpu_addon_status __attribute__((weak));
extern "C" volatile int32_t zorn_gpu27_done = 0;
static void zorn_gpu27_log_report(const char *tag, const char *s) {
    if (!s || !s[0]) return;
    printf("[ZORN27] gpu(%s): %.220s\n", tag, s);
    size_t n = strlen(s);
    if (n > 220) printf("[ZORN27] gpu(%s+): %.220s\n", tag, s + 220);
}
static void zorn_gpu27_worker(void *, wait_result_t) {
    printf("[ZORN27] gpu: starting SM8650 Adreno 750 (0x43051401) bring-up\n");
    padReadA750Clocks();
    padReadA750Rpmh(/*activateCx=*/true, /*observeSmmu=*/true, /*startGmuClocks=*/true);

    zorn_gpu27_log_report("cx", padA750CxReport);
    zorn_gpu27_log_report("smmu", padA750SmmuReport);
    zorn_gpu27_log_report("gmuclk", padA750GmuClockReport);
    zorn_gpu27_log_report("gmudma", padA750GmuDmaReport);
    zorn_gpu27_log_report("gmufw", padA750GmuFirmwareReport);
    zorn_gpu27_log_report("hfi", padA750HfiReport);
    zorn_gpu27_log_report("gx", padA750GxReport);
    zorn_gpu27_log_report("gpudma", padA750GpuDmaReport);
    zorn_gpu27_log_report("cp", padA750CpReport);
    zorn_gpu27_log_report("zap", padA750ZapReport);
    zorn_gpu27_log_report("vm", padA750ClientVmReport);
    zorn_gpu27_log_report("gfx", padA750GraphicsReport);
    if (&native_gpu_addon_stage) {
        printf("[ZORN27] gpu(addon): stage=%u status=%d\n",
               native_gpu_addon_stage, &native_gpu_addon_status ? native_gpu_addon_status : -1);
    }
    __atomic_store_n(&zorn_gpu27_done, 1, __ATOMIC_RELEASE);

    thread_terminate(current_thread());
}

extern "C" void zorn_gpu27_start(void) {
    static bool started = false;
    if (started) return;
    unsigned gpu_power = 0;
    if (!PE_parse_boot_argn("gpu-power", &gpu_power, sizeof(gpu_power)) || gpu_power < 9) {
        __atomic_store_n(&zorn_gpu27_done, 1, __ATOMIC_RELEASE);
        return;
    }
    started = true;
    thread_t th = nullptr;
    if (kernel_thread_start(zorn_gpu27_worker, nullptr, &th) == KERN_SUCCESS && th) {
        thread_deallocate(th);
    } else {
        __atomic_store_n(&zorn_gpu27_done, 1, __ATOMIC_RELEASE);
    }
}
