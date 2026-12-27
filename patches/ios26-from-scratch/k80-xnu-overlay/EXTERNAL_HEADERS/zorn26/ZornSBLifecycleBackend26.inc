
#if defined(ARM64_BOARD_CONFIG_ZORN)
#include "ZornSBBootObservation26.h"
static ZornSBLifecycle26 zornSB;
static uint64_t zornSBUniqueId;
static uint32_t zornSBBootObservationWithdrawn26;
static uint32_t zornSBBootArgsReservations26, zornSBBootArgsMore26;
static uint64_t zornSBBootArgsResults26[ZORN_SB_BOOTARG_READ_LIMIT26];
static uint32_t zornSBWallpaperMarkers26;
int zorn26_sb_begin(const char *path,int32_t pid,uint64_t uniqueId) {
    if (uniqueId && __atomic_load_n(&zornSBUniqueId, __ATOMIC_ACQUIRE) == uniqueId)
        __atomic_store_n(&zornSBBootObservationWithdrawn26, 1u, __ATOMIC_RELEASE);
    static const char expected[]="/System/Library/CoreServices/SpringBoard.app/SpringBoard";
    if(!path || pid<=0 || !uniqueId)return 0;
    unsigned i=0;
    while(expected[i] && path[i]==expected[i])++i;
    if(expected[i] || path[i])return 0;
    __atomic_fetch_add(&zornSB.attempts,1u,__ATOMIC_RELAXED);
    uint64_t empty=0;
    if(__atomic_compare_exchange_n(&zornSBUniqueId,&empty,uniqueId,0,__ATOMIC_RELAXED,__ATOMIC_RELAXED))
        __atomic_store_n(&zornSB.pid,pid,__ATOMIC_RELEASE);
    return 1;
}
static int zorn26_sb_claim(uint64_t uniqueId,uint32_t *state) {
    if(!uniqueId || __atomic_load_n(&zornSBUniqueId,__ATOMIC_RELAXED)!=uniqueId)return 0;
    uint32_t empty=0;
    return __atomic_compare_exchange_n(state,&empty,1u,0,__ATOMIC_RELAXED,__ATOMIC_RELAXED);
}
void zorn26_sb_activation_end(uint64_t uniqueId,int32_t result) {
    if(!zorn26_sb_claim(uniqueId,&zornSB.activationState))return;
    __atomic_store_n(&zornSB.activationResult,result,__ATOMIC_RELAXED);
    __atomic_store_n(&zornSB.activationState,2u,__ATOMIC_RELEASE);
}
void zorn26_sb_spawn_end(uint64_t uniqueId,int32_t result) {
    if(!zorn26_sb_claim(uniqueId,&zornSB.spawnState))return;
    __atomic_store_n(&zornSB.spawnResult,result,__ATOMIC_RELAXED);
    __atomic_store_n(&zornSB.spawnState,2u,__ATOMIC_RELEASE);
}
void zorn26_sb_exit(uint64_t uniqueId,int32_t status,uint32_t nameSpace,uint64_t code) {
    if(!zorn26_sb_claim(uniqueId,&zornSB.exitState))return;
    __atomic_store_n(&zornSB.exitStatus,status,__ATOMIC_RELAXED);
    __atomic_store_n(&zornSB.exitNamespace,nameSpace,__ATOMIC_RELAXED);
    __atomic_store_n(&zornSB.exitCode,code,__ATOMIC_RELAXED);
    __atomic_store_n(&zornSB.exitState,2u,__ATOMIC_RELEASE);
}
void zorn26_sb_snapshot(ZornSBLifecycle26 *out) {
    *out=(ZornSBLifecycle26){0};
    out->attempts=__atomic_load_n(&zornSB.attempts,__ATOMIC_RELAXED);
    out->pid=__atomic_load_n(&zornSB.pid,__ATOMIC_ACQUIRE);
    if(!out->pid)return;
    out->activationState=__atomic_load_n(&zornSB.activationState,__ATOMIC_ACQUIRE);
    if(out->activationState==2)out->activationResult=__atomic_load_n(&zornSB.activationResult,__ATOMIC_RELAXED);
    out->spawnState=__atomic_load_n(&zornSB.spawnState,__ATOMIC_ACQUIRE);
    if(out->spawnState==2)out->spawnResult=__atomic_load_n(&zornSB.spawnResult,__ATOMIC_RELAXED);
    out->exitState=__atomic_load_n(&zornSB.exitState,__ATOMIC_ACQUIRE);
    if(out->exitState==2) {
        out->exitStatus=__atomic_load_n(&zornSB.exitStatus,__ATOMIC_RELAXED);
        out->exitNamespace=__atomic_load_n(&zornSB.exitNamespace,__ATOMIC_RELAXED);
        out->exitCode=__atomic_load_n(&zornSB.exitCode,__ATOMIC_RELAXED);
    }
}

int zorn26_sb_boot_target_active(uint64_t identity)
{
    return identity && __atomic_load_n(&zornSBUniqueId, __ATOMIC_ACQUIRE) == identity
        && !__atomic_load_n(&zornSBBootObservationWithdrawn26, __ATOMIC_ACQUIRE)
        && __atomic_load_n(&zornSB.activationState, __ATOMIC_ACQUIRE) == 2
        && __atomic_load_n(&zornSB.activationResult, __ATOMIC_RELAXED) == 0
        && __atomic_load_n(&zornSB.exitState, __ATOMIC_ACQUIRE) == 0;
}

void zorn26_sb_bootargs_observe(uint64_t identity, int32_t error, uint32_t flag)
{
    if (!zorn26_sb_boot_target_active(identity))
        return;
    uint32_t slot = __atomic_load_n(&zornSBBootArgsReservations26, __ATOMIC_RELAXED);
    do {
        if (slot >= ZORN_SB_BOOTARG_READ_LIMIT26) {
            __atomic_store_n(&zornSBBootArgsMore26, 1u, __ATOMIC_RELEASE);
            return;
        }
    } while (!__atomic_compare_exchange_n(&zornSBBootArgsReservations26, &slot,
                                           slot + 1, 0, __ATOMIC_RELAXED, __ATOMIC_RELAXED));

    // Zero is the unpublished slot value. One store binds the raw return and
    // the classification so a reader never sees a partially published row.
    if (zorn26_sb_boot_target_active(identity)) {
        const uint64_t result = ((uint64_t)(uint32_t)error << 32) | flag;
        __atomic_store_n(&zornSBBootArgsResults26[slot], result, __ATOMIC_RELEASE);
    }
}

void zorn26_sb_boot_observation(ZornSBBootObservation26 *out)
{
    *out = (ZornSBBootObservation26){0};
    for (unsigned i = 0; i < ZORN_SB_BOOTARG_READ_LIMIT26; ++i) {
        const uint64_t result = __atomic_load_n(&zornSBBootArgsResults26[i], __ATOMIC_ACQUIRE);
        if (!result)
            continue;
        ++out->reads;
        out->readFlags |= (uint32_t)result;
        if (!out->firstReadError)
            out->firstReadError = (int32_t)(result >> 32);
    }
    out->moreReads = __atomic_load_n(&zornSBBootArgsMore26, __ATOMIC_ACQUIRE);
    out->markerBits = __atomic_load_n(&zornSBWallpaperMarkers26, __ATOMIC_ACQUIRE);
}

static void zorn26_sb_wallpaper_marker(uint64_t identity, const uint8_t *bytes,
    uint32_t length, uint64_t nativeBytes)
{
    if (length != nativeBytes || !zorn26_sb_boot_target_active(identity))
        return;
    // These complete lines come from the installed injection source's say().
    // Persist only a bit, never an added copy of SpringBoard's text.
    static const char *const lines[] = {
        "redwood26: SpringBoard: PosterBoard: prewarm asked\n",
        "PB prewarm callback\n",
        "PB prewarm main\n",
        "redwood26: SpringBoard: no PRSService\n",
        "redwood26: SpringBoard: the default wallpaper: asking (SBSUIWallpaperService)\n",
        "redwood26: SpringBoard: the default wallpaper: asking (no service class)\n",
        "redwood26: SpringBoard: the default wallpaper asked for (SBSUIWallpaperService)\n",
        "redwood26: SpringBoard: no +[SBSUIWallpaperService restoreDefaultWallpaper]\n",
    };
    for (unsigned i = 0; i < sizeof(lines) / sizeof(lines[0]); ++i) {
        if (length == strlen(lines[i]) && memcmp(bytes, lines[i], length) == 0) {
            __atomic_fetch_or(&zornSBWallpaperMarkers26, 1u << i, __ATOMIC_RELEASE);
            return;
        }
    }
}

// The exact PosterBoard launchd Program has its own first-process record.
static ZornSBLifecycle26 zornPB;
static uint64_t zornPBUniqueId;
static uint32_t zornPBOutputWithdrawn26;
int zorn26_pb_begin(const char *path,int32_t pid,uint64_t uniqueId) {
    if (uniqueId && __atomic_load_n(&zornPBUniqueId, __ATOMIC_ACQUIRE) == uniqueId)
        __atomic_store_n(&zornPBOutputWithdrawn26, 1u, __ATOMIC_RELEASE);
    static const char expected[]="/Applications/PosterBoard.app/PosterBoard";
    if(!path || pid<=0 || !uniqueId)return 0;
    unsigned i=0;
    while(expected[i] && path[i]==expected[i])++i;
    if(expected[i] || path[i])return 0;
    __atomic_fetch_add(&zornPB.attempts,1u,__ATOMIC_RELAXED);
    uint64_t empty=0;
    if(__atomic_compare_exchange_n(&zornPBUniqueId,&empty,uniqueId,0,__ATOMIC_RELAXED,__ATOMIC_RELAXED))
        __atomic_store_n(&zornPB.pid,pid,__ATOMIC_RELEASE);
    return 1;
}
static int zorn26_pb_claim(uint64_t uniqueId,uint32_t *state) {
    if(!uniqueId || __atomic_load_n(&zornPBUniqueId,__ATOMIC_RELAXED)!=uniqueId)return 0;
    uint32_t empty=0;
    return __atomic_compare_exchange_n(state,&empty,1u,0,__ATOMIC_RELAXED,__ATOMIC_RELAXED);
}
void zorn26_pb_activation_end(uint64_t uniqueId,int32_t result) {
    if(!zorn26_pb_claim(uniqueId,&zornPB.activationState))return;
    __atomic_store_n(&zornPB.activationResult,result,__ATOMIC_RELAXED);
    __atomic_store_n(&zornPB.activationState,2u,__ATOMIC_RELEASE);
}
void zorn26_pb_spawn_end(uint64_t uniqueId,int32_t result) {
    if(!zorn26_pb_claim(uniqueId,&zornPB.spawnState))return;
    __atomic_store_n(&zornPB.spawnResult,result,__ATOMIC_RELAXED);
    __atomic_store_n(&zornPB.spawnState,2u,__ATOMIC_RELEASE);
}
void zorn26_pb_exit(uint64_t uniqueId,int32_t status,uint32_t nameSpace,uint64_t code) {
    if (uniqueId && __atomic_load_n(&zornPBUniqueId, __ATOMIC_ACQUIRE) == uniqueId)
        __atomic_store_n(&zornPBOutputWithdrawn26, 1u, __ATOMIC_RELEASE);
    if(!zorn26_pb_claim(uniqueId,&zornPB.exitState))return;
    __atomic_store_n(&zornPB.exitStatus,status,__ATOMIC_RELAXED);
    __atomic_store_n(&zornPB.exitNamespace,nameSpace,__ATOMIC_RELAXED);
    __atomic_store_n(&zornPB.exitCode,code,__ATOMIC_RELAXED);
    __atomic_store_n(&zornPB.exitState,2u,__ATOMIC_RELEASE);
}
void zorn26_pb_snapshot(ZornSBLifecycle26 *out) {
    *out=(ZornSBLifecycle26){0};
    out->attempts=__atomic_load_n(&zornPB.attempts,__ATOMIC_RELAXED);
    out->pid=__atomic_load_n(&zornPB.pid,__ATOMIC_ACQUIRE);
    if(!out->pid)return;
    out->activationState=__atomic_load_n(&zornPB.activationState,__ATOMIC_ACQUIRE);
    if(out->activationState==2)out->activationResult=__atomic_load_n(&zornPB.activationResult,__ATOMIC_RELAXED);
    out->spawnState=__atomic_load_n(&zornPB.spawnState,__ATOMIC_ACQUIRE);
    if(out->spawnState==2)out->spawnResult=__atomic_load_n(&zornPB.spawnResult,__ATOMIC_RELAXED);
    out->exitState=__atomic_load_n(&zornPB.exitState,__ATOMIC_ACQUIRE);
    if(out->exitState==2) {
        out->exitStatus=__atomic_load_n(&zornPB.exitStatus,__ATOMIC_RELAXED);
        out->exitNamespace=__atomic_load_n(&zornPB.exitNamespace,__ATOMIC_RELAXED);
        out->exitCode=__atomic_load_n(&zornPB.exitCode,__ATOMIC_RELAXED);
    }
}

// Ordinary output belongs only to the first successfully spawned PosterBoard image.
static int zorn26_pb_output_is_target(uint64_t id) {
    return id && __atomic_load_n(&zornPBUniqueId, __ATOMIC_ACQUIRE) == id
        && !__atomic_load_n(&zornPBOutputWithdrawn26, __ATOMIC_ACQUIRE)
        && __atomic_load_n(&zornPB.activationState, __ATOMIC_ACQUIRE) == 2
        && __atomic_load_n(&zornPB.activationResult, __ATOMIC_RELAXED) == 0
        && __atomic_load_n(&zornPB.spawnState, __ATOMIC_ACQUIRE) == 2
        && __atomic_load_n(&zornPB.spawnResult, __ATOMIC_RELAXED) == 0
        && __atomic_load_n(&zornPB.exitState, __ATOMIC_ACQUIRE) == 0;
}

// Ordinary successful scalar writes to stderr only. At most 32 bounded 96-byte
// copies per first process; no executable,register,stack or IPC inspection.
static ZornSBStderr26 zornSBStderr;
static uint32_t zornSBStderrLock;
int zorn26_sb_stderr_reserve(uint64_t uniqueId) {
    if(!uniqueId || __atomic_load_n(&zornSBUniqueId,__ATOMIC_RELAXED)!=uniqueId)return 0;
    uint32_t attempts=__atomic_load_n(&zornSBStderr.attempts,__ATOMIC_RELAXED);
    if(attempts>=32)return 0;
    return __atomic_compare_exchange_n(&zornSBStderr.attempts,&attempts,attempts+1,0,__ATOMIC_RELAXED,__ATOMIC_RELAXED);
}
void zorn26_sb_stderr_commit(uint64_t uniqueId,const uint8_t *bytes,uint32_t length,uint64_t nativeBytes,int error) {
    if(!uniqueId || __atomic_load_n(&zornSBUniqueId,__ATOMIC_RELAXED)!=uniqueId)return;
    if(error || !bytes || !length || length>ZORN_SB_STDERR_PROBE_BYTES26 || nativeBytes<length) {
        __atomic_fetch_add(&zornSBStderr.copyErrors,1u,__ATOMIC_RELEASE);return;
    }
    zorn26_sb_wallpaper_marker(uniqueId, bytes, length, nativeBytes);
    if (length > sizeof(zornSBStderr.tail)) {
        bytes += length - sizeof(zornSBStderr.tail);
        length = sizeof(zornSBStderr.tail);
    }
    uint32_t empty=0;
    if(!__atomic_compare_exchange_n(&zornSBStderrLock,&empty,1u,0,__ATOMIC_ACQUIRE,__ATOMIC_RELAXED)) {
        __atomic_fetch_add(&zornSBStderr.contention,1u,__ATOMIC_RELEASE);return;
    }
    uint32_t keep=zornSBStderr.length;
    if(keep>48-length)keep=48-length;
    uint32_t skip=zornSBStderr.length-keep;
    for(uint32_t i=0;i<keep;++i)zornSBStderr.tail[i]=zornSBStderr.tail[skip+i];
    for(uint32_t i=0;i<length;++i)zornSBStderr.tail[keep+i]=bytes[i];
    zornSBStderr.length=keep+length;
    zornSBStderr.nativeBytes+=nativeBytes;
    ++zornSBStderr.captured;
    __atomic_store_n(&zornSBStderrLock,0u,__ATOMIC_RELEASE);
}
void zorn26_sb_stderr_snapshot(ZornSBStderr26 *out) {
    *out=(ZornSBStderr26){0};
    out->copyErrors=__atomic_load_n(&zornSBStderr.copyErrors,__ATOMIC_ACQUIRE);
    out->contention=__atomic_load_n(&zornSBStderr.contention,__ATOMIC_ACQUIRE);
    uint32_t empty=0;
    if(!__atomic_compare_exchange_n(&zornSBStderrLock,&empty,1u,0,__ATOMIC_ACQUIRE,__ATOMIC_RELAXED)) {out->busy=1;out->attempts=__atomic_load_n(&zornSBStderr.attempts,__ATOMIC_ACQUIRE);return;}
    out->attempts=__atomic_load_n(&zornSBStderr.attempts,__ATOMIC_ACQUIRE);
    out->captured=zornSBStderr.captured;out->nativeBytes=zornSBStderr.nativeBytes;out->length=zornSBStderr.length;
    for(uint32_t i=0;i<out->length;++i)out->tail[i]=zornSBStderr.tail[i];
    __atomic_store_n(&zornSBStderrLock,0u,__ATOMIC_RELEASE);
}
#endif
