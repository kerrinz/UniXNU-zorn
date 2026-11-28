// SPDX-License-Identifier: BSD-2-Clause-Patent
#include "ZornStockMigrationWire.h"
#include <CommonCrypto/CommonDigest.h>
#include <fcntl.h>
#include <limits.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <sys/sysctl.h>

static NSString *const migrationBundleRoot = @"/private/var/containers/Bundle/Application";
static NSString *const migrationInbox = @"/private/var/staged_system_apps";

static NSString *privateVarPath(NSString *path)
{
    return [path hasPrefix:@"/var/"] ? [@"/private" stringByAppendingString:path] : path;
}

static BOOL hasOriginalExecutable(NSString *path, NSString *identifier, NSString *expectedSHA)
{
    // Foundation may shorten a canonical /private/var path back to /var.
    // The POSIX resolved path checks the actual directory and retains the mount name.
    const char *rawPath = path.fileSystemRepresentation;
    char checked[PATH_MAX];
    if (!rawPath || !realpath(rawPath, checked) || std::strcmp(checked, rawPath))
        return NO;
    NSBundle *bundle = [NSBundle bundleWithPath:path];
    NSString *exe = privateVarPath(bundle.executablePath);
    if (![bundle.bundleIdentifier isEqualToString:identifier] ||
        ![exe.stringByDeletingLastPathComponent isEqualToString:path])
        return NO;
    int fd = open(exe.fileSystemRepresentation, O_RDONLY | O_NOFOLLOW | O_CLOEXEC | O_NONBLOCK);
    if (fd < 0)
        return NO;
    struct stat st;
    constexpr off_t limit = 64 << 20;
    BOOL matches = NO;
    if (fstat(fd, &st) == 0 && S_ISREG(st.st_mode) && (st.st_mode & 0111) &&
        st.st_size > 0 && st.st_size <= limit) {
        CC_SHA256_CTX hash;
        CC_SHA256_Init(&hash);
        std::array<unsigned char, 16384> bytes{};
        off_t left = st.st_size;
        while (left) {
            ssize_t got = read(fd, bytes.data(), std::min<size_t>(bytes.size(), left));
            if (got <= 0)
                break;
            CC_SHA256_Update(&hash, bytes.data(), static_cast<CC_LONG>(got));
            left -= got;
        }
        unsigned char digest[CC_SHA256_DIGEST_LENGTH];
        CC_SHA256_Final(digest, &hash);
        char hex[2 * sizeof(digest) + 1] = {};
        for (size_t i = 0; i < sizeof(digest); ++i)
            snprintf(hex + 2 * i, 3, "%02x", digest[i]);
        matches = !left && [expectedSHA isEqualToString:@(hex)];
    }
    close(fd);
    return matches;
}

static BOOL migrationDirectory(NSString *path)
{
    struct stat st;
    return lstat(path.fileSystemRepresentation, &st) == 0 && S_ISDIR(st.st_mode);
}

static unsigned stagedApp(NSString *identifier, NSString *name, NSString *digest)
{
    unsigned result = 0;
    NSString *stage = [migrationInbox stringByAppendingPathComponent:name];
    if (migrationDirectory(stage)) {
        result |= ZORN_MIGRATION_CALCULATOR_STAGED_DIR;
        if (hasOriginalExecutable(stage, identifier, digest))
            result |= ZORN_MIGRATION_CALCULATOR_STAGED;
    }

    return result;
}

static bool reportInitialStaging(NSString *calculator, NSString *weather)
{
    if (calculator.length != 64 || weather.length != 64)
        return false;
    unsigned report = ZORN_MIGRATION_STAGING_VERSION |
        stagedApp(@"com.apple.calculator", @"Calculator.app", calculator) |
        (stagedApp(@"com.apple.weather", @"Weather.app", weather) << 1);
    return sysctlbyname(ZORN_MIGRATION_SYSCTL, nullptr, nullptr, &report, sizeof(report)) == 0;
}

static unsigned sampleMigrationApp(Class proxyClass, NSArray<NSString *> *containers,
                                   NSString *identifier, NSString *name, NSString *digest,
                                   unsigned shift)
{
    unsigned result = stagedApp(identifier, name, digest);
    id proxy = [proxyClass applicationProxyForIdentifier:identifier];
    NSURL *url = [proxy respondsToSelector:@selector(bundleURL)] ? [proxy bundleURL] : nil;
    NSString *active = [url isKindOfClass:NSURL.class] && url.isFileURL ? url.path : nil;
    active = privateVarPath(active);
    NSString *placeholder = [@"/System/Library/AppPlaceholders" stringByAppendingPathComponent:name];
    if ([active isEqualToString:placeholder])
        result |= ZORN_MIGRATION_CALCULATOR_PLACEHOLDER;
    id state = [proxy respondsToSelector:@selector(appState)] ? [proxy appState] : nil;
    BOOL valid = [state respondsToSelector:@selector(isValid)] && [state isValid];
    NSString *systemPath = [@"/Applications" stringByAppendingPathComponent:name];
    if (valid && [active isEqualToString:systemPath] && hasOriginalExecutable(systemPath, identifier, digest))
        result |= ZORN_MIGRATION_CALCULATOR_SYSTEM;
    for (NSString *entry in containers) {
        if (![[NSUUID alloc] initWithUUIDString:entry])
            continue;
        NSString *folder = [migrationBundleRoot stringByAppendingPathComponent:entry];
        NSString *path = [folder stringByAppendingPathComponent:name];
        if (!migrationDirectory(path))
            continue;
        result |= ZORN_MIGRATION_CALCULATOR_CONTAINER_DIR;
        if (!hasOriginalExecutable(path, identifier, digest))
            continue;
        result |= ZORN_MIGRATION_CALCULATOR_INSTALLED;
        if (valid && [active isEqualToString:path])
            result |= ZORN_MIGRATION_CALCULATOR_REGISTERED;
    }
    // Each application's fields are adjacent in the wire format.
    return result << shift;
}

static BOOL migrationCurrent(NSString *name)
{
    NSString *path = [@"/private/var/mobile/Library/Preferences" stringByAppendingPathComponent:name];
    return [[NSDictionary dictionaryWithContentsOfFile:path][@"LastSystemVersion"] isEqual:@"23G90"];
}

static int reportMigration(Class proxyClass, NSString *calculator, NSString *weather)
{
#ifdef ZORN_POPULATED_MIGRATION_OBSERVER
    const unsigned expectedMode = 2;
#else
    const unsigned expectedMode = 3;
#endif
    unsigned mode = 0;
    size_t length = sizeof(mode);
    if (!calculator || !weather || calculator.length != 64 || weather.length != 64 ||
        sysctlbyname("kern.zorn26_data_mode", &mode, &length, nullptr, 0) != 0 ||
        length != sizeof(mode) || mode != expectedMode)
        return 7;
    for (unsigned n = 1; n <= ZORN_MIGRATION_MAX_SAMPLES; ++n) {
        @autoreleasepool {
            NSDictionary *setup = [NSDictionary dictionaryWithContentsOfFile:
                @"/private/var/mobile/Library/Preferences/com.apple.purplebuddy.plist"];
            unsigned flags = 0;
            if ([setup[@"SetupDone"] isEqual:@YES] && [setup[@"SetupFinishedAllSteps"] isEqual:@YES])
                flags |= ZORN_MIGRATION_SETUP_DONE;
            if (migrationCurrent(@"com.apple.migration.plist"))
                flags |= ZORN_MIGRATION_LEGACY_CURRENT;
            if (migrationCurrent(@"com.apple.DataMigration.plist"))
                flags |= ZORN_MIGRATION_NATIVE_CURRENT;
            struct stat inbox;
            if (lstat(migrationInbox.fileSystemRepresentation, &inbox) == 0 &&
                S_ISDIR(inbox.st_mode) && inbox.st_uid == 501 && inbox.st_gid == 501)
                flags |= ZORN_MIGRATION_MOBILE_INBOX;
            NSArray *containers = [[NSFileManager defaultManager]
                contentsOfDirectoryAtPath:migrationBundleRoot error:nullptr];
            if (containers.count > 512)
                return 8;
            flags |= sampleMigrationApp(proxyClass, containers, @"com.apple.calculator", @"Calculator.app", calculator, 0);
            flags |= sampleMigrationApp(proxyClass, containers, @"com.apple.weather", @"Weather.app", weather, 1);
            unsigned report = ZORN_MIGRATION_SAMPLE_VERSION | (n << ZORN_MIGRATION_SEQUENCE_SHIFT) | flags;
            if (sysctlbyname(ZORN_MIGRATION_SYSCTL, nullptr, nullptr, &report, sizeof(report)) != 0)
                return 9;
        }
        if (n < ZORN_MIGRATION_MAX_SAMPLES)
            sleep(9);
    }
    return 0;
}
