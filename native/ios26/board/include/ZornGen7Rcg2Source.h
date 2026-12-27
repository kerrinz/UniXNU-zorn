/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef ZORN_GEN7_RCG2_SOURCE_H
#define ZORN_GEN7_RCG2_SOURCE_H
#include <stdint.h>
#include <stddef.h>
namespace ZornGen7Clock {
enum class RcgSource : uint32_t {Unknown,MiCodeD9e81e6PineappleGmu,MiCodeD9e81e6PineappleHub,MiCodeD9e81e6GccCpussUbwcp};
/* Immutable exact d9e81e6 gpucc-pineapple.c metadata,not runtime object/clock
 * registration or chosen K80 rate/parent/voltage/geometry policy. Distinct
 * registered source identity must already come from actual native framework.
 * All pointer tables below describe source text only,never provider instances,
 * mapping/owner handles or an instantiated clock graph/model/test fixture.
 */
namespace {
struct RcgRateRow {uint32_t frequency,source,pre_div;};
struct RcgParentRow {uint32_t source,config;};
struct RcgSourceData {uint32_t cmd;const RcgRateRow *rates;size_t rate_count;const RcgParentRow *parents;size_t parent_count;};
constexpr RcgRateRow gmu_rcg_rates[]={{19200000u,0u,1u},{260000000u,4u,3u},{625000000u,4u,3u}};
constexpr RcgParentRow gmu_rcg_parents[]={{0u,0u},{3u,1u},{4u,3u},{1u,5u},{2u,6u}};
constexpr RcgRateRow hub_rcg_rates[]={{200000000u,1u,5u},{300000000u,1u,3u}};
constexpr RcgParentRow hub_rcg_parents[]={{0u,0u},{4u,3u},{1u,5u},{2u,6u}};
// Exact GCC selector13: the consumer alias says DDRSS, but the provider is CPUSS.
constexpr RcgRateRow cpuss_rcg_rates[]={{300000000u,1u,1u},{403000000u,5u,3u},{533000000u,3u,3u},{710666667u,3u,2u}};
constexpr RcgParentRow cpuss_rcg_parents[]={{0u,0u},{2u,1u},{6u,2u},{4u,3u},{3u,4u},{5u,5u},{1u,6u}};
constexpr RcgSourceData cpuss_rcg_data={0x63004u,cpuss_rcg_rates,4u,cpuss_rcg_parents,7u};
constexpr RcgRateRow rcg_cxo={19200000u,0u,1u}; // Source safe-config parking row,not measured/chosen XO.
constexpr RcgSourceData gmu_rcg_data={0x9318u,gmu_rcg_rates,3u,gmu_rcg_parents,5u};
constexpr RcgSourceData hub_rcg_data={0x93ecu,hub_rcg_rates,2u,hub_rcg_parents,4u};
constexpr const RcgSourceData *rcgSourceData(RcgSource s)
{return s==RcgSource::MiCodeD9e81e6PineappleGmu?&gmu_rcg_data:s==RcgSource::MiCodeD9e81e6PineappleHub?&hub_rcg_data:s==RcgSource::MiCodeD9e81e6GccCpussUbwcp?&cpuss_rcg_data:nullptr;}
}
}
#endif
