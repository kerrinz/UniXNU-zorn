// SPDX-License-Identifier: BSD-2-Clause-Patent
#import <Foundation/Foundation.h>
#include <algorithm>
#include <array>
#include <cstdio>
#include <cstring>
#include <dlfcn.h>
#include <unistd.h>

// The existing K80 ScreenProbe uses the same UniXNU-houji Launch Services
// bundle lookup. This probe does not register or modify any application.
@interface NSObject (ZornBuiltinApps)
+ (id)applicationProxyForIdentifier:(NSString *)identifier;
- (NSURL *)bundleURL;
- (id)appState;
- (BOOL)isValid;
+ (id)defaultWorkspace;
- (BOOL)openApplicationWithBundleID:(NSString *)identifier;
@end

#ifdef ZORN_STOCK_MIGRATION_OBSERVER
#include "StockMigrationProbe.inc"
#endif

// Signatures and UID selector from XNU's public libproc.h and proc_info.h.
using ListProcesses = int (*)(uint32_t, uint32_t, void *, int);
using ProcessPath = int (*)(int, void *, uint32_t);

static pid_t matchingProcess(NSString *exe, ListProcesses list, ProcessPath path)
{
    if (!list || !path)
        return -1;
    constexpr uint32_t uidOnly = 4;
    std::array<pid_t, 512> pids{};
    int bytes = list(uidOnly, getuid(), pids.data(), sizeof(pids));
    if (bytes <= 0 || bytes >= int(sizeof(pids)) || bytes % sizeof(pid_t))
        return -1;
    for (size_t i = 0; i < size_t(bytes) / sizeof(pid_t); ++i) {
        if (pids[i] <= 0)
            continue;
        std::array<char, 4096> actual{};
        if (path(pids[i], actual.data(), actual.size()) > 0 && actual.back() == 0 &&
            std::strcmp(actual.data(), exe.fileSystemRepresentation) == 0)
            return pids[i];
    }
    return 0;
}

static NSDictionary *observeLaunch(id workspace, NSString *identifier, NSString *exe)
{
    auto list = reinterpret_cast<ListProcesses>(dlsym(RTLD_DEFAULT, "proc_listpids"));
    auto path = reinterpret_cast<ProcessPath>(dlsym(RTLD_DEFAULT, "proc_pidpath"));
    pid_t previous = matchingProcess(exe, list, path);
    BOOL accepted = [workspace respondsToSelector:@selector(openApplicationWithBundleID:)] &&
        [workspace openApplicationWithBundleID:identifier];
    pid_t observed = 0;
    if (accepted) {
        for (unsigned attempt = 0; attempt < 25; ++attempt) {
            observed = matchingProcess(exe, list, path);
            if (observed != 0)
                break;
            usleep(200000);
        }
    }
    return @{@"accepted": @(accepted), @"initial_pid": @(previous), @"observed_pid": @(observed)};
}

static NSDictionary *inspectApp(Class proxyClass, NSString *identifier, NSString *expected, id workspace)
{
    id proxy = [proxyClass applicationProxyForIdentifier:identifier];
    NSURL *url = [proxy respondsToSelector:@selector(bundleURL)] ? [proxy bundleURL] : nil;
    NSString *path = [url isKindOfClass:NSURL.class] && url.isFileURL ? url.path : nil;
    id state = [proxy respondsToSelector:@selector(appState)] ? [proxy appState] : nil;
    BOOL registered = [path isEqualToString:expected] &&
        [state respondsToSelector:@selector(isValid)] && [state isValid];
    NSString *exe = [NSBundle bundleWithPath:expected].executablePath;
    BOOL executable = exe && [exe hasPrefix:[expected stringByAppendingString:@"/"]] &&
        [[NSFileManager defaultManager] isExecutableFileAtPath:exe];
    NSMutableDictionary *result = [@{@"bundle_id": identifier, @"registered_at_system_path": @(registered),
        @"registered_path": path ?: NSNull.null, @"executable_present": @(executable)} mutableCopy];
    if (workspace && registered && executable)
        result[@"launch"] = observeLaunch(workspace, identifier, exe);
    return result;
}

int main(int argc, const char *argv[])
{
    @autoreleasepool {
        if (getuid() != 501 || geteuid() != 501)
            return 1;
        BOOL launch = argc == 2 && strcmp(argv[1], "--launch") == 0;
#ifdef ZORN_STOCK_MIGRATION_OBSERVER
        BOOL report = argc == 4 && strcmp(argv[1], "--migration-report") == 0;
#else
        BOOL report = NO;
#endif
        if (argc != 1 && !launch && !report)
            return 7;
        alarm(report ? 240 : 25);
#ifdef ZORN_STOCK_MIGRATION_OBSERVER
        if (report && !reportInitialStaging(@(argv[2]), @(argv[3])))
            return 10;
#endif
        if (!dlopen("/System/Library/Frameworks/CoreServices.framework/CoreServices", RTLD_NOW | RTLD_LOCAL))
            return 2;
        Class cls = NSClassFromString(@"LSApplicationProxy");
        if (![cls respondsToSelector:@selector(applicationProxyForIdentifier:)])
            return 3;

        @try {
#ifdef ZORN_STOCK_MIGRATION_OBSERVER
            if (report)
                return reportMigration(cls, @(argv[2]), @(argv[3]));
#endif
            Class workspaceClass = NSClassFromString(@"LSApplicationWorkspace");
            id workspace = launch && [workspaceClass respondsToSelector:@selector(defaultWorkspace)] ?
                [workspaceClass defaultWorkspace] : nil;
            NSDictionary *setup = [NSDictionary dictionaryWithContentsOfFile:
                @"/private/var/mobile/Library/Preferences/com.apple.purplebuddy.plist"];
            NSDictionary *migration = [NSDictionary dictionaryWithContentsOfFile:
                @"/private/var/mobile/Library/Preferences/com.apple.migration.plist"];
            BOOL setupDone = [setup[@"SetupDone"] isEqual:@YES] && [setup[@"SetupFinishedAllSteps"] isEqual:@YES];
            BOOL buildMatches = [migration[@"LastSystemVersion"] isEqual:@"23G90"];
            NSArray *apps = @[
                inspectApp(cls, @"com.apple.calculator", @"/Applications/Calculator.app", workspace),
                inspectApp(cls, @"com.apple.weather", @"/Applications/Weather.app", workspace),
            ];
            BOOL fullyRegistered = YES;
            BOOL processesObserved = YES;
            for (NSDictionary *app in apps) {
                fullyRegistered &= [app[@"registered_at_system_path"] boolValue] && [app[@"executable_present"] boolValue];
                NSDictionary *request = app[@"launch"];
                processesObserved &= [request[@"accepted"] boolValue] && [request[@"observed_pid"] intValue] > 0;
            }
            NSData *json = [NSJSONSerialization dataWithJSONObject:
                @{@"setup_done": @(setupDone), @"last_system_build_matches": @(buildMatches), @"apps": apps}
                options:NSJSONWritingSortedKeys error:nullptr];
            if (!json || fwrite(json.bytes, 1, json.length, stdout) != json.length ||
                fputc('\n', stdout) == EOF || fflush(stdout) != 0)
                return 4;
            return setupDone && buildMatches && fullyRegistered && (!launch || processesObserved) ? 0 : 5;
        } @catch (NSException *) {
            return 6;
        }
    }
}
