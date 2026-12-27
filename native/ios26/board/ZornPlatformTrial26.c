#include "ZornSignedRootSelector26.h"
// SPDX-License-Identifier: BSD-2-Clause-Patent
#include "ZornPlatformTrial26.h"
#include <stdint.h>
#include <kern/thread.h>
#include <kern/debug.h>
#include <pexpert/pexpert.h>
#include <pexpert/device_tree.h>
#include <string.h>
extern void IOSleep(unsigned int);
static unsigned attempted;
static unsigned recovery_ready;
static uint64_t finish_counter;
static uint64_t pet_interval;
struct RawSmc {uint64_t status,flags,elapsed;};
// Exact K80 Gunyah watchdog register ABI from retained ZornWatchdog.h and
// drivers/virt/gunyah/gh_virt_wdt.c. No guessed watchdog MMIO or fake result.
static struct RawSmc wdt(uint32_t function,uint32_t arg1,uint32_t arg2)
{
    register uint64_t x0 __asm__("x0")=function,x1 __asm__("x1")=arg1,x2 __asm__("x2")=arg2,x3 __asm__("x3")=0;
    __asm__ volatile("smc #0":"+r"(x0),"+r"(x1),"+r"(x2),"+r"(x3)::
        "x4","x5","x6","x7","x8","x9","x10","x11","x12","x13","x14","x15","x16","x17","cc","memory");
    return (struct RawSmc){x0,x1,x2};
}
extern void zorn_audio_pa_mute_for_reboot(void) __attribute__((weak));
void zorn26_reset_prearmed_recovery(void)
{
    if (zorn_audio_pa_mute_for_reboot) zorn_audio_pa_mute_for_reboot();
    // Same SMC PSCI SYSTEM_RESET as actual K80 DTS/legacy reset path. The
    // future host must FIRST freshly verify/prearm Recovery BCB;this kernel
    // performs no storage read/write and cannot prove a Recovery destination.
    __asm__ volatile("dsb sy":::"memory");register uint64_t x0 __asm__("x0")=0x84000009;
    __asm__ volatile("smc #0":"+r"(x0)::"x1","x2","x3","x4","x5","x6","x7","x8","x9","x10","x11","x12","x13","x14","x15","x16","x17","cc","memory");
    // Returned reset is an actual failure;do not invent success,retry it or
    // touch storage. Already armed hardware watchdog remains the fallback.
    for(;;)__asm__ volatile("wfi");
}
static bool string_property(DTEntry entry,const char *name,const char *wanted,bool list)
{
    void const *raw=0;unsigned length=0;if(SecureDTGetProperty(entry,name,&raw,&length)!=kSuccess || !raw || !length || length>1024)return false;
    const char *p=(const char *)raw;unsigned at=0;const size_t n=strlen(wanted);
    while(at<length){unsigned start=at;while(at<length && p[at])++at;if(at==length)return false;
        if(at-start==n && !memcmp(p+start,wanted,n))return list || at+1==length;
        ++at;if(!list)return false;}
    return false;
}
bool zorn26_platform_trial_admit(void)
{
    DTEntry root,chosen;int enabled=0,disk=0,watchdog=0,prearmed=0,seconds=0;
    if(SecureDTLookupEntry(0,"/",&root)!=kSuccess || SecureDTLookupEntry(0,"/chosen",&chosen)!=kSuccess ||
       !string_property(root,"compatible","xiaomi,zorn",true) || !string_property(root,"compatible","qcom,sm8650",true) ||
       !string_property(chosen,"psci-method","smc",false))return false;
    PE_parse_boot_argn("zorn26_platform_trial",&enabled,sizeof(enabled));
    PE_parse_boot_argn("zorn26_installed_root_trial",&disk,sizeof(disk));
    // Independent installed-disk validation, not a RAM OS or an unrestricted
    // production session. The original platform-only selector stays <=30s.
    if(disk==1){
        int selected=0;
        if(enabled || !PE_parse_boot_argn("zorn26_root",&selected,sizeof(selected)) || selected!=1 ||
           !zorn26_signed_root_selected())return false;
        DTEntry map;const void *raw=0;unsigned bytes=0;
        if(SecureDTLookupEntry(0,"/chosen/memory-map",&map)==kSuccess &&
           (SecureDTGetProperty(map,"RAMDisk",&raw,&bytes)==kSuccess ||
            SecureDTGetProperty(map,"RAMDisk1",&raw,&bytes)==kSuccess ||
            SecureDTGetProperty(map,"PackedRAMDisk",&raw,&bytes)==kSuccess))return false;
    }else if(disk || enabled!=1)return false;
    if(!PE_parse_boot_argn("zorn_wdt",&watchdog,sizeof(watchdog)) || watchdog!=1 ||
       !PE_parse_boot_argn("zorn26_prearmed_recovery",&prearmed,sizeof(prearmed)) || prearmed!=1 ||
       !PE_parse_boot_argn("zorn26_trial_seconds",&seconds,sizeof(seconds)) ||
       seconds<(disk?30:1) || seconds>(disk?1200:30))return false;
    // Exact mode/root identity is metadata admission,never a hardware lease
    // or proof of BCB contents. The external fresh runner must establish that.
    return true;
}
static void deadline_worker(void *context,wait_result_t result)
{
    (void)context;(void)result;
    uint64_t now=__builtin_arm_rsr64("CNTPCT_EL0");
    uint64_t next_pet=pet_interval && now<finish_counter && finish_counter-now>pet_interval?
        now+pet_interval:finish_counter;
    while(__builtin_arm_rsr64("CNTPCT_EL0")<finish_counter){
        now=__builtin_arm_rsr64("CNTPCT_EL0");
        if(pet_interval && now>=next_pet){
            // Same retained K80 PET ABI as the original bounded17 GUI loop.
            // A real error exits immediately; never synthesize status/retry.
            if(now>=finish_counter || wdt(0x86000007u,0,0).status)
                zorn26_reset_prearmed_recovery();
            now=__builtin_arm_rsr64("CNTPCT_EL0");
            if(now>=finish_counter)break;
            next_pet=finish_counter-now>pet_interval?now+pet_interval:finish_counter;
        }
        IOSleep(10);
    }
    zorn26_reset_prearmed_recovery();
}
bool zorn26_platform_trial_start(void)
{
    if(!zorn26_platform_trial_admit())return false;unsigned expected=0;
    if(!__atomic_compare_exchange_n(&attempted,&expected,1u,false,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE))return false;
    int seconds=0;PE_parse_boot_argn("zorn26_trial_seconds",&seconds,sizeof(seconds));
    int disk=0;PE_parse_boot_argn("zorn26_installed_root_trial",&disk,sizeof(disk));
    const uint64_t hz=__builtin_arm_rsr64("CNTFRQ_EL0"),now=__builtin_arm_rsr64("CNTPCT_EL0");
    if(hz<1000000 || hz>1000000000 || (uint64_t)seconds>(UINT64_MAX-now)/hz)return false;
    finish_counter=now+hz*(unsigned)seconds;
    pet_interval=disk?hz*10u:0;
    zorn26_platform_terminal_init(finish_counter);
    // Original normal WDT1 initialization sequence,once. Every failure exits
    // through the already-prearmed Recovery destination;there is no SMC retry
    // or invented backend ACK. Original45s bark/55s bite remain unchanged.
    // Only the explicit installed-root mode pets before its absolute deadline;
    // a stalled worker still loses this original independent watchdog.
    struct RawSmc r=wdt(0x86000006u,0,0);if(r.status)zorn26_reset_prearmed_recovery();
    if(r.flags&1){r=wdt(0x86000005u,2,0);if(r.status)zorn26_reset_prearmed_recovery();}
    r=wdt(0x86000008u,45000,55000);if(r.status)zorn26_reset_prearmed_recovery();
    r=wdt(0x86000007u,0,0);if(r.status)zorn26_reset_prearmed_recovery();
    r=wdt(0x86000005u,3,0);if(r.status)zorn26_reset_prearmed_recovery();
    r=wdt(0x86000006u,0,0);if(r.status || !(r.flags&1))zorn26_reset_prearmed_recovery();
    thread_t thread=THREAD_NULL;const kern_return_t raw=kernel_thread_start(deadline_worker,0,&thread);
    if(raw!=KERN_SUCCESS || thread==THREAD_NULL)zorn26_reset_prearmed_recovery();
    thread_deallocate(thread);
    __atomic_store_n(&recovery_ready, 1u, __ATOMIC_RELEASE);return true;
}

bool zorn26_platform_recovery_ready(void)
{
    return __atomic_load_n(&recovery_ready, __ATOMIC_ACQUIRE) &&
        __builtin_arm_rsr64("CNTPCT_EL0") < finish_counter;
}

uint64_t zorn26_platform_trial_remaining_us(void)
{
    if (!__atomic_load_n(&recovery_ready, __ATOMIC_ACQUIRE))
        return 0;
    const uint64_t now = __builtin_arm_rsr64("CNTPCT_EL0");
    const uint64_t hz = __builtin_arm_rsr64("CNTFRQ_EL0");
    if (now >= finish_counter || hz < 1000000)
        return 0;
    const uint64_t rem = finish_counter - now;
    return (rem / hz) * 1000000ull + ((rem % hz) * 1000000ull) / hz;
}
