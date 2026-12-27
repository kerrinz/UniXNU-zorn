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
static uint64_t finish_counter;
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
void zorn26_reset_prearmed_recovery(void)
{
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
    DTEntry root,chosen;int enabled=0,watchdog=0,prearmed=0,seconds=0;
    if(SecureDTLookupEntry(0,"/",&root)!=kSuccess || SecureDTLookupEntry(0,"/chosen",&chosen)!=kSuccess ||
       !string_property(root,"compatible","xiaomi,zorn",true) || !string_property(root,"compatible","qcom,sm8650",true) ||
       !string_property(chosen,"psci-method","smc",false))return false;
    if(!PE_parse_boot_argn("zorn26_platform_trial",&enabled,sizeof(enabled)) || enabled!=1 ||
       !PE_parse_boot_argn("zorn_wdt",&watchdog,sizeof(watchdog)) || watchdog!=1 ||
       !PE_parse_boot_argn("zorn26_prearmed_recovery",&prearmed,sizeof(prearmed)) || prearmed!=1 ||
       !PE_parse_boot_argn("zorn26_trial_seconds",&seconds,sizeof(seconds)) || seconds<1 || seconds>30)return false;
    // Exact mode/root identity is metadata admission,never a hardware lease
    // or proof of BCB contents. The external fresh runner must establish that.
    return true;
}
static void deadline_worker(void *context,wait_result_t result)
{
    (void)context;(void)result;
    while(__builtin_arm_rsr64("CNTPCT_EL0")<finish_counter)IOSleep(10);
    zorn26_reset_prearmed_recovery();
}
bool zorn26_platform_trial_start(void)
{
    if(!zorn26_platform_trial_admit())return false;unsigned expected=0;
    if(!__atomic_compare_exchange_n(&attempted,&expected,1u,false,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE))return false;
    int seconds=0;PE_parse_boot_argn("zorn26_trial_seconds",&seconds,sizeof(seconds));
    const uint64_t hz=__builtin_arm_rsr64("CNTFRQ_EL0"),now=__builtin_arm_rsr64("CNTPCT_EL0");
    if(hz<1000000 || hz>1000000000 || (uint64_t)seconds>(UINT64_MAX-now)/hz)return false;
    finish_counter=now+hz*(unsigned)seconds;zorn26_platform_terminal_init(finish_counter);
    // Original normal WDT1 initialization sequence,once. Every failure exits
    // through the already-prearmed Recovery destination;there is no SMC retry
    // or invented backend ACK. Original45s bark/55s bite exceed max30s trial.
    struct RawSmc r=wdt(0x86000006u,0,0);if(r.status)zorn26_reset_prearmed_recovery();
    if(r.flags&1){r=wdt(0x86000005u,2,0);if(r.status)zorn26_reset_prearmed_recovery();}
    r=wdt(0x86000008u,45000,55000);if(r.status)zorn26_reset_prearmed_recovery();
    r=wdt(0x86000007u,0,0);if(r.status)zorn26_reset_prearmed_recovery();
    r=wdt(0x86000005u,3,0);if(r.status)zorn26_reset_prearmed_recovery();
    r=wdt(0x86000006u,0,0);if(r.status || !(r.flags&1))zorn26_reset_prearmed_recovery();
    thread_t thread=THREAD_NULL;const kern_return_t raw=kernel_thread_start(deadline_worker,0,&thread);
    if(raw!=KERN_SUCCESS || thread==THREAD_NULL)zorn26_reset_prearmed_recovery();
    thread_deallocate(thread);return true;
}
