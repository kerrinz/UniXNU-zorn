/* SPDX-License-Identifier: BSD-2-Clause-Patent */
/*
 * Active initial lock-screen poster setup and diagnostics for iOS 26 PosterBoard.
 */
#include <CoreFoundation/CoreFoundation.h>
#include <dispatch/dispatch.h>
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <os/lock.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static void
zp_say(const char *format, ...)
{
	char line[768];
	va_list ap;
	int n;

	va_start(ap, format);
	n = vsnprintf(line, sizeof(line), format, ap);
	va_end(ap);
	if (n <= 0) {
		return;
	}
	if (n >= (int)sizeof(line)) {
		n = (int)sizeof(line) - 1;
	}
	(void)write(STDERR_FILENO, line, (size_t)n);
}

static const char *
zp_str(id object, char *buffer, size_t size)
{
	const char *c = nil != object
	    ? ((const char *(*)(id, SEL))objc_msgSend)(object, sel_registerName("UTF8String"))
	    : "nil";

	strlcpy(buffer, c != NULL ? c : "?", size);
	for (char *p = buffer; *p; p++) {
		if (*p == '\n' || *p == '\r') {
			*p = ' ';
		}
	}
	return buffer;
}

static const char *
zp_desc(id object, char *buffer, size_t size)
{
	id text = object != nil ? ((id (*)(id, SEL))objc_msgSend)(object, sel_registerName("description")) : nil;
	return zp_str(text, buffer, size);
}

static unsigned long
zp_count(id object)
{
	SEL count = sel_registerName("count");

	return object != nil && ((BOOL (*)(id, SEL, SEL))objc_msgSend)(object, sel_registerName("respondsToSelector:"), count)
	    ? ((unsigned long (*)(id, SEL))objc_msgSend)(object, count) : 0;
}

static int
zp_swizzle(const char *class_name, const char *selector, IMP replacement, IMP *original)
{
	Class cls = objc_getClass(class_name);
	Method m = cls != Nil ? class_getInstanceMethod(cls, sel_registerName(selector)) : NULL;

	if (m == NULL) {
		zp_say("zornposter26: -[%s %s]: not found\n", class_name, selector);
		return 0;
	}
	IMP prev = method_setImplementation(m, replacement);
	if (original != NULL) {
		*original = prev;
	}
	return 1;
}

static void (*orig_setup_coordinators)(id, SEL);
static id g_pb_store;
static int g_initial_tried;
static int g_empty_retried;

static void
zp_uncaught_exception(id exc)
{
	char name_buf[96], reason_buf[180], frame_buf[96];
	id name = exc != nil ? ((id (*)(id, SEL))objc_msgSend)(exc, sel_registerName("name")) : nil;
	id reason = exc != nil ? ((id (*)(id, SEL))objc_msgSend)(exc, sel_registerName("reason")) : nil;
	id frames = exc != nil ? ((id (*)(id, SEL))objc_msgSend)(exc, sel_registerName("callStackSymbols")) : nil;

	zp_say("zornposter26: EXC name=%.80s\n", zp_str(name, name_buf, sizeof(name_buf)));
	zp_str(reason, reason_buf, sizeof(reason_buf));
	zp_say("zornposter26: EXC reason=%.85s\n", reason_buf);
	if (strlen(reason_buf) > 85) {
		zp_say("zornposter26: EXC reason2=%.85s\n", reason_buf + 85);
	}
	unsigned long n = zp_count(frames);
	if (n > 10) {
		n = 10;
	}
	for (unsigned long i = 0; i < n; i++) {
		id sym = ((id (*)(id, SEL, unsigned long))objc_msgSend)(frames, sel_registerName("objectAtIndex:"), i);
		zp_say("zornposter26: EXC[%lu] %.85s\n", i, zp_str(sym, frame_buf, sizeof(frame_buf)));
	}
}

static off_t g_metal_log_offset = 0;

static void
zp_dump_metal_problems(void)
{
	int fd = open("/private/var/tmp/k80-metal-problems.log", O_RDONLY);
	if (fd < 0) {
		zp_say("zornposter26: METAL: open err=%d\n", errno);
		return;
	}
	if (g_metal_log_offset > 0 && lseek(fd, g_metal_log_offset, SEEK_SET) < 0) {
		zp_say("zornposter26: METAL: lseek err=%d\n", errno);
		close(fd);
		return;
	}
	char buf[4097];
	ssize_t rd = read(fd, buf, sizeof(buf) - 1);
	close(fd);
	if (rd < 0) {
		zp_say("zornposter26: METAL: read err=%d\n", errno);
		return;
	}
	if (rd == 0) {
		if (g_metal_log_offset == 0) {
			zp_say("zornposter26: METAL: empty\n");
		}
		return;
	}
	g_metal_log_offset += rd;
	buf[rd] = '\0';
	int lines = 0;
	char *cur = buf;
	while (*cur && lines < 24) {
		char *nl = strchr(cur, '\n');
		if (nl != NULL) {
			*nl = '\0';
		}
		if (*cur != '\0') {
			size_t len = strlen(cur);
			int chunk = 0;
			for (size_t off = 0; off < len; off += 76, chunk++) {
				zp_say("zornposter26: METAL[%d.%d]: %.76s\n", lines, chunk, cur + off);
			}
			lines++;
		}
		if (nl == NULL) {
			break;
		}
		cur = nl + 1;
	}
	if (lines == 0 && g_metal_log_offset == rd) {
		zp_say("zornposter26: METAL: whitespace-only rd=%ld\n", (long)rd);
	}
}

static void
zp_dump_metal_timer(void *context)
{
	(void)context;
	zp_dump_metal_problems();
}

static void
zp_setup_coordinators(id self, SEL sel)
{
	g_pb_store = self;
	zp_say("zornposter26: captured data store\n");
	if (orig_setup_coordinators != NULL) {
		orig_setup_coordinators(self, sel);
	}
}

static os_unfair_lock *
zp_state_lock(id store)
{
	unsigned count = 0;
	Ivar *ivars = class_copyIvarList(object_getClass(store), &count);
	os_unfair_lock *lock = NULL;

	if (ivars == NULL) {
		return NULL;
	}
	for (unsigned i = 0; i < count; i++) {
		const char *type = ivar_getTypeEncoding(ivars[i]);

		if (ivar_getOffset(ivars[i]) == 0xc4 && type != NULL && strncmp(type, "{os_unfair_lock", 15) == 0) {
			zp_say("zornposter26: data store state lock is %s\n", ivar_getName(ivars[i]));
			lock = (os_unfair_lock *)((char *)store + 0xc4);
			break;
		}
	}
	free(ivars);
	return lock;
}

static void zp_report(void *context);

static void
zp_make_initial_posters(id role)
{
	char a[160], b[600];
	Class helper = objc_getClass("PBFInitialPosterHelper");
	SEL make = sel_registerName("initialPosterConfigurationsWithModelCoordinatorProvider:role:");
	SEL ingest = sel_registerName("processIncomingPosterConfiguration:completion:");
	id configurations;

	if (g_initial_tried++ || helper == Nil || class_getClassMethod(helper, make) == NULL ||
	    !((BOOL (*)(id, SEL, SEL))objc_msgSend)(g_pb_store, sel_registerName("respondsToSelector:"), ingest)) {
		zp_say("zornposter26: helper or ingest selector unavailable\n");
		return;
	}

	os_unfair_lock *lock = zp_state_lock(g_pb_store);
	if (lock != NULL) {
		os_unfair_lock_lock(lock);
	}
	configurations = ((id (*)(Class, SEL, id, id))objc_msgSend)(helper, make, g_pb_store, role);
	if (lock != NULL) {
		os_unfair_lock_unlock(lock);
	}

	unsigned long total = zp_count(configurations);
	zp_say("zornposter26: initial posters for %s, asked again: %lu\n", zp_desc(role, a, sizeof(a)), total);
	for (unsigned long i = 0; i < total; i++) {
		id configuration = ((id (*)(id, SEL, unsigned long))objc_msgSend)(configurations, sel_registerName("objectAtIndex:"), i);

		zp_say("zornposter26: handing in %.80s\n", zp_desc(configuration, b, sizeof(b)));
		((void (*)(id, SEL, id, void (^)(id, id)))objc_msgSend)(g_pb_store, ingest, configuration, ^(id result, id error) {
			char e[600];

			(void)result;
			zp_say("zornposter26: incoming poster: %s%.80s\n", error != nil ? "error " : "added",
			    error != nil ? zp_desc(error, e, sizeof(e)) : "");
		});
	}
	dispatch_after_f(dispatch_time(DISPATCH_TIME_NOW, 10 * NSEC_PER_SEC), dispatch_get_global_queue(0, 0), NULL, zp_report);
}

static void
zp_report(void *context)
{
	char a[160], b[600];
	id roles, extensions;

	(void)context;
	zp_dump_metal_problems();
	if (g_pb_store == nil) {
		Class glue = objc_getClass("PBFPosterExtensionDataStoreXPCServiceGlue");
		id shared = glue != Nil ? ((id (*)(Class, SEL))objc_msgSend)(glue, sel_registerName("sharedInstance")) : nil;
		id error = nil;
		id store = shared != nil ? ((id (*)(id, SEL, id *))objc_msgSend)(shared, sel_registerName("_dataStoreWithError:"), &error) : nil;

		zp_say("zornposter26: _dataStoreWithError: %.75s\n", zp_desc(store, a, sizeof(a)));
		if (error != nil) {
			zp_say("zornposter26: _dataStoreError: %.80s\n", zp_desc(error, b, sizeof(b)));
		}
		if (g_pb_store == nil) {
			g_pb_store = store;
		}
		if (g_pb_store == nil) {
			return;
		}
	}

	extensions = ((id (*)(id, SEL))objc_msgSend)(g_pb_store, sel_registerName("knownExtensions"));
	unsigned long ext_count = zp_count(extensions);
	zp_say("zornposter26: %lu poster extensions known\n", ext_count);

	roles = ((id (*)(Class, SEL))objc_msgSend)(objc_getClass("PBFPosterExtensionDataStore"), sel_registerName("supportedRoles"));
	roles = ((id (*)(id, SEL))objc_msgSend)(roles, sel_registerName("allObjects"));
	for (unsigned long i = 0; i < zp_count(roles); i++) {
		id role = ((id (*)(id, SEL, unsigned long))objc_msgSend)(roles, sel_registerName("objectAtIndex:"), i);
		id error = nil;
		id posters = ((id (*)(id, SEL, id, id *))objc_msgSend)(g_pb_store, sel_registerName("posterConfigurationsForRole:error:"),
		    role, &error);
		unsigned long count = zp_count(posters);

		zp_say("zornposter26: role %s: %lu posters%s%.55s\n", zp_desc(role, a, sizeof(a)), count,
		    error != nil ? ", err=" : "", error != nil ? zp_desc(error, b, sizeof(b)) : "");
		if (error == nil && strcmp(a, "PRPosterRoleLockScreen") == 0) {
			for (unsigned long j = 0; j < count && j < 4; j++) {
				id p = ((id (*)(id, SEL, unsigned long))objc_msgSend)(posters, sel_registerName("objectAtIndex:"), j);
				SEL pbid = sel_registerName("providerBundleIdentifier");
				if (p != nil && ((BOOL (*)(id, SEL, SEL))objc_msgSend)(p, sel_registerName("respondsToSelector:"), pbid)) {
					id bid = ((id (*)(id, SEL))objc_msgSend)(p, pbid);
					zp_say("zornposter26: lock[%lu]=%.85s\n", j, zp_str(bid, b, sizeof(b)));
				} else {
					zp_say("zornposter26: lock[%lu]=%.85s\n", j, zp_desc(p, b, sizeof(b)));
				}
			}
			if (count == 0 && ext_count != 0) {
				zp_make_initial_posters(role);
			}
		}
	}

	if (ext_count == 0 && !g_empty_retried++) {
		dispatch_after_f(dispatch_time(DISPATCH_TIME_NOW, 15 * NSEC_PER_SEC), dispatch_get_global_queue(0, 0), NULL, zp_report);
	}
}

__attribute__((constructor))
static void
zornposter26_init(void)
{
	const char *name = getprogname();

	if (name == NULL || strcmp(name, "PosterBoard") != 0) {
		return;
	}
	void *set_handler = dlsym(RTLD_DEFAULT, "NSSetUncaughtExceptionHandler");
	if (set_handler != NULL) {
		typedef void (*zp_exc_fn_t)(id);
		((void (*)(zp_exc_fn_t))set_handler)(zp_uncaught_exception);
		zp_say("zornposter26: exception handler installed\n");
	}
	zp_say("zornposter26: loaded into PosterBoard (pid %d)\n", getpid());
	(void)zp_swizzle("PBFPosterExtensionDataStore", "_setupRoleCoordinators",
	    (IMP)zp_setup_coordinators, (IMP *)&orig_setup_coordinators);
	dispatch_after_f(dispatch_time(DISPATCH_TIME_NOW, 35 * NSEC_PER_SEC),
	    dispatch_get_global_queue(0, 0), NULL, zp_report);
	dispatch_after_f(dispatch_time(DISPATCH_TIME_NOW, 60 * NSEC_PER_SEC),
	    dispatch_get_global_queue(0, 0), NULL, zp_dump_metal_timer);
}
