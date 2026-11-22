#!/usr/bin/env python3
"""Run the exact launcher container logic with controlled framework and mount results."""
from pathlib import Path
import subprocess,sys,tempfile
source=Path(sys.argv[1]).read_text()
body=source[source.index('int ramApplicationContainer('):source.index('\nstruct Registration {')]
body=body.replace('dlopen(', 'mockDlopen(').replace('statfs(', 'mockStatfs(')
body=body.replace('NSClassFromString(', 'mockClassFromString(')
pre=r'''
#import <Foundation/Foundation.h>
#include <cassert>
#include <cerrno>
#include <cstring>
#include <dlfcn.h>
#include <sys/mount.h>

static NSString *const BundleID = @"org.unixnu.screen-probe";
static NSURL *containerURL;
static bool allocatorAvailable = true;
static bool loadAvailable = true;
static bool classAvailable;
static bool selectorAvailable = true;
static NSError *allocationError;
static int report(const char *, int status) { return status; }
static bool sameFs = true;
static bool ramFs = true;
static unsigned requested;
@interface MCMAppDataContainer : NSObject
+ (id)containerWithIdentifier:(NSString *)identifier createIfNecessary:(BOOL)create
                      existed:(BOOL *)existed error:(NSError **)error;
- (NSURL *)url;
@end
@implementation MCMAppDataContainer
+ (id)containerWithIdentifier:(NSString *)identifier createIfNecessary:(BOOL)create
                      existed:(BOOL *)existed error:(NSError **)error {
    assert([identifier isEqual:BundleID] && create && !existed && error);
    *error = allocationError;
    ++requested;
    return allocatorAvailable ? [MCMAppDataContainer new] : nil;
}
- (NSURL *)url { return containerURL; }
@end
static Class mockClassFromString(NSString *name) {
    assert([name isEqualToString:@"MCMAppDataContainer"]);
    if (!classAvailable) return Nil;
    return selectorAvailable ? MCMAppDataContainer.class : NSObject.class;
}
static void *mockDlopen(const char *, int) {
    classAvailable = loadAvailable;
    return loadAvailable ? &requested : nullptr;
}
static int mockStatfs(const char *name, struct statfs *out) {
    const bool anchor = !std::strcmp(name, "/private/var");
    std::memset(out, 0, sizeof(*out));
    std::strcpy(out->f_fstypename, anchor || ramFs ? "ramfs" : "apfs");
    std::memset(&out->f_fsid, (anchor || sameFs) ? 1 : 2, sizeof(out->f_fsid));
    return 0;
}
'''
tests=r'''
int main() {
    @autoreleasepool {
        NSString *result = nil;
        loadAvailable=false;
        assert(ramApplicationContainer(result)==24 && !requested && !result);
        loadAvailable=true;
        selectorAvailable=false;
        assert(ramApplicationContainer(result)==25 && !requested && !result);
        loadAvailable=false; // The class is already loaded, so skip dlopen.
        selectorAvailable=true;
        allocatorAvailable=false;
        assert(ramApplicationContainer(result)==26 && requested==1 && !result);
        allocationError=[NSError errorWithDomain:NSPOSIXErrorDomain code:ENOENT userInfo:nil];
        assert(ramApplicationContainer(result)==30 && !result);
        allocationError=[NSError errorWithDomain:NSPOSIXErrorDomain code:EACCES userInfo:nil];
        assert(ramApplicationContainer(result)==31 && !result);
        allocatorAvailable=true;
        allocationError=nil;
        assert(ramApplicationContainer(result)==27 && !result);
        containerURL=[NSURL fileURLWithPath:@"/private/var/mobile/Containers/Data/Application-other/ZornTest"];
        assert(ramApplicationContainer(result)==28 && !result);
        containerURL=[NSURL fileURLWithPath:@"/private/var/mobile/Containers/Data/Application/ZornTest"];
        sameFs=false;
        assert(ramApplicationContainer(result)==29 && !result);
        sameFs=true;
        ramFs=false;
        assert(ramApplicationContainer(result)==29 && !result);
        ramFs=true;
        assert(ramApplicationContainer(result)==0 && [result isEqual:containerURL.path]);
    }
}
'''
with tempfile.TemporaryDirectory(prefix='zorn461-container-') as temp:
    file=Path(temp)/'container.mm'
    binary=file.with_suffix('')
    file.write_text(pre+body+tests)
    subprocess.run(['xcrun','clang++','-std=c++17','-fobjc-arc','-Wall','-Wextra','-Werror','-framework','Foundation',
                    file,'-o',binary],check=True)
    subprocess.run([binary],check=True)
print('PASS loaded class, framework, selector, allocator, error mapping, URL, path, FSID and filesystem type')
