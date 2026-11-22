// SPDX-License-Identifier: BSD-2-Clause-Patent
#import <Foundation/Foundation.h>
#include <cerrno>
#include <cstdio>
#include <dlfcn.h>
#include <mach/mach_time.h>
#include <sys/sysctl.h>
#include <unistd.h>
#include "ZornScreenProbeSync401.h"

// Launch Services bundle lookup follows UniXNU-houji's public registrar.
// The one bundle-ID launch request follows Procursus uikittools-ng/uiopen.m.
@interface NSObject (ScreenProbeLaunchServices)
+ (id)defaultWorkspace;
+ (id)applicationProxyForIdentifier:(NSString *)identifier;
- (NSURL *)bundleURL;
- (BOOL)openApplicationWithBundleID:(NSString *)identifier;
@end

namespace {
namespace Sync = ZornScreenProbeSync401;
NSString *const BundleID = @"org.unixnu.screen-probe";
NSString *const BundlePath = @"/Applications/ScreenProbe.app";
constexpr uint64_t WaitUntilUs = 220000000;
constexpr uint64_t MinimumOpenLeadUs = 2500000;
constexpr useconds_t PollUs = 100000;

int report(const char *state, int code)
{
    fprintf(stderr, "K80 ScreenProbe opener %s status=%d\n", state, code);
    return code;
}

uint64_t microseconds(mach_timebase_info_data_t scale)
{
    return uint64_t(__uint128_t(mach_absolute_time()) * scale.numer / scale.denom / 1000);
}

int openRegisteredProbe()
{
    if (!dlopen("/System/Library/Frameworks/CoreServices.framework/CoreServices", RTLD_NOW | RTLD_LOCAL))
        return report("launch_services_unavailable", 6);
    Class proxyClass = NSClassFromString(@"LSApplicationProxy");
    Class workspaceClass = NSClassFromString(@"LSApplicationWorkspace");
    if (![proxyClass respondsToSelector:@selector(applicationProxyForIdentifier:)] ||
        ![workspaceClass respondsToSelector:@selector(defaultWorkspace)])
        return report("bundle_lookup_unavailable", 7);
    id proxy = [proxyClass applicationProxyForIdentifier:BundleID];
    NSURL *url = [proxy respondsToSelector:@selector(bundleURL)] ? [proxy bundleURL] : nil;
    if (![url isKindOfClass:NSURL.class] || !url.isFileURL || ![url.path isEqualToString:BundlePath])
        return report("bundle_registration_mismatch", 8);
    id workspace = [workspaceClass defaultWorkspace];
    if (![workspace respondsToSelector:@selector(openApplicationWithBundleID:)])
        return report("foreground_request_unavailable", 9);
    return [workspace openApplicationWithBundleID:BundleID] ?
        report("foreground_request_accepted", 0) : report("foreground_request_refused", 10);
}
}

int main()
{
    @autoreleasepool {
        if (getuid() != 501 || geteuid() != 501) return report("wrong_uid", 1);
        mach_timebase_info_data_t scale{};
        if (mach_timebase_info(&scale) != KERN_SUCCESS || !scale.denom)
            return report("clock_unavailable", 2);
        // Bound a blocking Launch Services call independently of the poll.
        alarm(230);
        while (microseconds(scale) < WaitUntilUs) {
            Sync::Plan plan{};
            size_t size = sizeof(plan);
            if (sysctlbyname(Sync::Sysctl, &plan, &size, nullptr, 0) == 0) {
                const uint64_t now = microseconds(scale);
                if (size != sizeof(plan) || !Sync::valid(plan, now) ||
                    plan.plannedUs < now || plan.plannedUs - now < MinimumOpenLeadUs)
                    return report("plan_too_late_or_invalid", 3);
                @try { return openRegisteredProbe(); }
                @catch (NSException *) { return report("launch_services_exception", 11); }
            }
            if (errno != ENOENT) return report("plan_read_failed", 4);
            usleep(PollUs);
        }
        return report("plan_timeout", 5);
    }
}
