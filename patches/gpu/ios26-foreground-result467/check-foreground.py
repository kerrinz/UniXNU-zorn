#!/usr/bin/env python3
"""Exercise the exact foreground request with a local test service."""
from pathlib import Path
import subprocess
import sys
import tempfile

launcher = Path(sys.argv[1]).read_text()
body = launcher[launcher.index('int foregroundResult('):launcher.index('\nstruct Registration {')]
body = body.replace('dlopen(', 'mockLoad(').replace('dlsym(', 'mockLookup(')
body = body.replace('NSClassFromString(', 'mockClass(')
fixture = r'''
#import <Foundation/Foundation.h>
#include <cassert>
#include <chrono>
#include <dlfcn.h>
#include <mach/mach_time.h>
#include <unistd.h>

NSString *const BundleID = @"org.unixnu.screen-probe";
static unsigned requests;
static bool loadAvailable = true, factoryAvailable = true, optionsAvailable = true;
static bool deliver = true, returnProcess = true, duplicate;
static NSError *replyError;
int report(const char *, int code) { return code; }
uint64_t microseconds(mach_timebase_info_data_t)
{
    return std::chrono::duration_cast<std::chrono::microseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count();
}

@interface FakeFrontBoard : NSObject
+ (id)optionsWithDictionary:(NSDictionary *)options;
- (void)openApplication:(NSString *)bundle withOptions:(id)options
              completion:(void (^)(id process, NSError *error))completion;
@end
@implementation FakeFrontBoard
+ (id)optionsWithDictionary:(NSDictionary *)options
{
    assert(options.count == 0);
    return optionsAvailable ? options : nil;
}
- (void)openApplication:(NSString *)bundle withOptions:(id)options
              completion:(void (^)(id process, NSError *error))completion
{
    assert([bundle isEqualToString:BundleID] && [options count] == 0);
    ++requests;
    if (!deliver) return;
    [NSTimer scheduledTimerWithTimeInterval:0.001 repeats:NO block:^(NSTimer *) {
        completion(returnProcess ? [NSObject new] : nil, replyError);
        if (duplicate) completion(nil, [NSError errorWithDomain:@"other" code:15 userInfo:nil]);
    }];
}
@end

static void *mockLoad(const char *, int) { return loadAvailable ? &requests : nullptr; }
static void *mockFactory() { return (__bridge_retained void *)[FakeFrontBoard new]; }
static void *mockLookup(void *, const char *) {
    return factoryAvailable ? reinterpret_cast<void *>(mockFactory) : nullptr;
}
static Class mockClass(NSString *) { return FakeFrontBoard.class; }
'''
test = r'''
int main()
{
    @autoreleasepool {
        const auto open = [&] { return openForeground({}, microseconds({}) + 100000); };
        loadAvailable = false;
        assert(open() == 32 && requests == 0);
        loadAvailable = true;
        factoryAvailable = false;
        assert(open() == 33 && requests == 0);
        factoryAvailable = true;
        optionsAvailable = false;
        assert(open() == 33 && requests == 0);
        optionsAvailable = true;
        assert(openForeground({}, microseconds({})) == 34 && requests == 0);

        deliver = false;
        assert(open() == 34 && requests == 1);
        deliver = true;
        returnProcess = false;
        assert(open() == 37 && requests == 2);
        replyError = [NSError errorWithDomain:@"Example" code:1 userInfo:nil];
        assert(open() == 35 && requests == 3);
        NSError *locked = [NSError errorWithDomain:@"Example" code:2 userInfo:@{
            NSLocalizedFailureReasonErrorKey:@"The request cannot be completed as the system is locked."
        }];
        replyError = [NSError errorWithDomain:@"Outer" code:1 userInfo:@{NSUnderlyingErrorKey:locked}];
        assert(open() == 36 && requests == 4);
        replyError = nil;
        returnProcess = true;
        duplicate = true;
        assert(open() == 0 && requests == 5);
    }
}
'''
with tempfile.TemporaryDirectory(prefix='zorn467-foreground-') as d:
    source = Path(d)/'foreground.mm'
    binary = source.with_suffix('')
    source.write_text(fixture+body+test)
    subprocess.run(['xcrun','clang++','-std=c++17','-fobjc-arc','-Wall','-Wextra','-Werror',
                    '-framework','Foundation',source,'-o',binary],check=True)
    subprocess.run([binary],timeout=10,check=True)
print('PASS single-bundle default request, success, denied and locked responses, deadline, duplicate callback')
