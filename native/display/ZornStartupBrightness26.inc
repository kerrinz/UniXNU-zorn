// SPDX-License-Identifier: BSD-2-Clause-Patent
// Included by the iOS26 UFS owner before root registration/PID1 EL0, hence
// before this build schedules the GPU/display worker. Reuse the K80 O11
// transport; the Houji n3 backlight remains disabled. One attempt per boot.
#include "ZornDsiBrightness.h"
#include <IOKit/IODeviceMemory.h>
struct ZornStartupBrightnessBus26 {
    volatile uint32_t *base;
    uint64_t frequency;
    static uint64_t counter() {
        uint64_t v;
        __asm__ volatile("isb\n\tmrs %0, cntpct_el0" : "=r"(v) :: "memory");
        return v;
    }
    uint32_t read(unsigned offset) {
        uint32_t v=base[offset/4];
        __asm__ volatile("dsb sy" ::: "memory");
        return v;
    }
    void write(unsigned offset,uint32_t v) {
        base[offset/4]=v;
        __asm__ volatile("dsb sy" ::: "memory");
    }
    void delay(unsigned us) {
        uint64_t start=counter(),ticks=(frequency*us+999999)/1000000;
        while(counter()-start<ticks) __asm__ volatile("yield" ::: "memory");
    }
};
static char zornStartupBrightnessLine26[192];
static unsigned zornStartupBrightnessState26;
extern "C" bool zorn26_platform_recovery_ready();
static bool zorn26_startup_dim10()
{
    unsigned empty=0;
    if (!__atomic_compare_exchange_n(&zornStartupBrightnessState26,&empty,1,false,
            __ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE))
        return empty==2;
    if (!preemption_enabled() || ml_at_interrupt_context() || !ml_get_interrupts_enabled() ||
            !zorn26_platform_recovery_ready())
        return false;
    uint64_t frequency;
    __asm__ volatile("mrs %0, cntfrq_el0" : "=r"(frequency));
    if (!frequency || frequency>1000000000) return false;
    auto memory=IODeviceMemory::withRange(0x0ae94000,0x1000);
    auto map=memory?memory->map(kIOMapInhibitCache):nullptr;
    if (!map || !map->getVirtualAddress() || map->getPhysicalAddress()!=0x0ae94000 ||
            map->getLength()!=0x1000) {
        return false;
    }
    ZornStartupBrightnessBus26 bus{reinterpret_cast<volatile uint32_t *>(map->getVirtualAddress()),frequency};
    ZornBrightness::Panel<ZornStartupBrightnessBus26,30> panel(bus);
    bool ok=panel.run(ZornBrightness::Dim);
    snprintf(zornStartupBrightnessLine26,sizeof(zornStartupBrightnessLine26),
        "K80 DIM10 ok=%u err=%u old=%u target=%u got=%u writes=%u reads=%u ack=%x tout=%x uncertain=%u\r\n",
        ok,panel.error,panel.before,panel.target,panel.after,panel.writes,panel.readbacks,
        panel.ack,panel.timeouts,panel.executionUncertain());
    IOLog("%s",zornStartupBrightnessLine26);
    if (panel.executionUncertain()) {
        // Uncertain FIFO execution: keep the mapping and stop startup. There
        // is no new memory DMA allocation; the independent WDT owns recovery.
        static IOMemoryMap *retainedMap;
        static IODeviceMemory *retainedMemory;
        retainedMap=map.detach(); retainedMemory=memory.detach();
        (void)retainedMap; (void)retainedMemory;
    }
    __atomic_store_n(&zornStartupBrightnessState26,ok?2u:3u,__ATOMIC_RELEASE);
    return ok;
}
