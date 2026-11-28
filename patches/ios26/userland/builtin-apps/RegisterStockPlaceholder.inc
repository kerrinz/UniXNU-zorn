// SPDX-License-Identifier: MIT
#if HOUJI_SYSTEM_APPS_IOS26
// Native URL registration follows the published UIKit Tools API. Keep the
// original bundle, signing metadata, capabilities and data-container policy.
@interface NSObject (ZornStockApplicationRegistration)
- (BOOL)registerApplication:(NSURL *)url;
@end

static NSURL *stockBundleURLReplacingPlaceholder(NSURL *current, NSString *name,
                                                 NSString *identifier) {
    if (![current isKindOfClass:NSURL.class] || !current.isFileURL ||
        ![name.lastPathComponent isEqual:name] || ![name.pathExtension isEqual:@"app"]) return nil;
    NSString *placeholder = [@"/System/Library/AppPlaceholders" stringByAppendingPathComponent:name];
    if (![current.path isEqual:placeholder]) return nil;

    NSString *path = [@"/Applications" stringByAppendingPathComponent:name];
    NSBundle *stock = [NSBundle bundleWithPath:path];
    NSString *exe = stock.executablePath;
    NSString *prefix = [path stringByAppendingString:@"/"];
    if (![stock.bundleIdentifier isEqual:identifier] ||
        ![[NSBundle bundleWithPath:placeholder].bundleIdentifier isEqual:identifier] ||
        ![exe hasPrefix:prefix] || ![[NSFileManager defaultManager] isExecutableFileAtPath:exe]) return nil;
    return [NSURL fileURLWithPath:path isDirectory:YES];
}

static void registerStockPlaceholder(id workspace, Class proxyClass, SEL lookup,
                                     NSString *name, NSString *identifier) {
    id proxy = send1(proxyClass, NSStringFromSelector(lookup), identifier);
    NSURL *current = [proxy respondsToSelector:@selector(bundleURL)] ? send0(proxy, @"bundleURL") : nil;
    NSURL *stock = stockBundleURLReplacingPlaceholder(current, name, identifier);
    if (!stock) return;
    if (![workspace respondsToSelector:@selector(registerApplication:)]) {
        note([NSString stringWithFormat:@"PLACEHOLDER %@ native URL registration unavailable", identifier]);
        return;
    }
    BOOL accepted = [workspace registerApplication:stock];
    proxy = send1(proxyClass, NSStringFromSelector(lookup), identifier);
    NSURL *after = [proxy respondsToSelector:@selector(bundleURL)] ? send0(proxy, @"bundleURL") : nil;
    note([NSString stringWithFormat:@"PLACEHOLDER %@ accepted=%d resolved=%@", identifier, accepted, after.path]);
}
#endif
