/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef ZORN_GEN7_RPMH_NATIVE_CACHE_H
#define ZORN_GEN7_RPMH_NATIVE_CACHE_H
#include "ZornGen7RpmhCompletion.h"
namespace ZornGen7Rpmh {
enum class NativeCacheState : uint32_t {Sleep=0,WakeOnly=1,ActiveOnly=2};
struct NativeCacheEntry {uint32_t address,sleep_value,wake_value;};
struct ActualNativeCacheFields {
    IOSimpleLock *guard;
    NativeCacheEntry *entries;size_t capacity;
    volatile uint32_t *used;
    volatile bool *dirty;const volatile bool *in_solver_mode;
    const volatile uint32_t *controller_flags;
};
enum class NativeCacheAssessment : uint32_t {
    InputUnavailable,SourceInputRejected,SourceSolverRejected,SourceCapacityRejected,SourceCacheReturned
};
struct NativeCacheResult {
    NativeCacheAssessment assessment;bool source_return_available;int32_t source_return;
    uint32_t commands_cached;
};
/* Actual native controller CPU cache mutation from pinned rpmh.c,not a hardware
 * queue/model,flush,standalone-mode bypass,physical vote/IRQ/owner/lease proof.
 * Root supplies live initialized dedicated cache+guard/flags/solver/dirty/used
 * state for THIS real RSC controller,shared by every reader/writer/PM path.
 * Source250 is original software cache capacity,not K80 hardware geometry.
 * UINT_MAX initializes only a genuinely newly consumed cache entry's two
 * source unset fields;it is not an invented rail/voltage/controller response.
 * Native entry layout is private;no Linux struct/list/wire ABI is claimed.
 *
 * Active check_ctrlr_state reads actual solver flag/state before fill/cache.
 * Preserve source capacity rejection BEFORE address search,per-command guard,
 * partial mutation and dirty=(both initialized && either changed) OR prior.
 * Never revert cache on downstream issue/timeout/failure. Cache return0 proves
 * ONLY source cache stage. For original SLEEP/WAKE async this is the entire
 * __rpmh_write action:hardware flush is deferred to source PM path,not faked
 * complete/IRQ. For ACTIVE,real channel/reservation/issue still mandatory.
 * No borrowed data/locks/instances/requests executed or initialized in build.
 */
class NativeCommandCache final {
public:
    explicit NativeCommandCache(const ActualNativeCacheFields &);
    NativeCacheResult cacheActual(NativeCacheState,const TcsCommand *,uint32_t);
    NativeCommandCache(const NativeCommandCache &)=delete;
    NativeCommandCache &operator=(const NativeCommandCache &)=delete;
private:
    friend class NativeBatchController;friend class NativeBatchRequest;
    const ActualNativeCacheFields fields_;
    bool inputs() const;
};
static_assert(sizeof(NativeCacheEntry)==12 && alignof(NativeCacheEntry)==4);
}
#endif
