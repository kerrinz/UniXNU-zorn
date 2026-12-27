/* SPDX-License-Identifier: GPL-2.0-only */
// Static source descriptor data, never a selected rate, voltage or hardware
// state. Original C zero initializers/NULLs remain distinct from missing input.
namespace ZornGen7PhysicalClockSource {
constexpr int32_t levels=10,regulators=1,num_rate_max=11;
constexpr int32_t corners[]={0,48,56,64,128,144,192,256,320,384,416};
constexpr NativePllVcoRange vco[]={{249600000u,2100000000u}};
constexpr uint64_t rate_max_1[]={0u,0u,615000000u,0u,1100000000u,0u,1600000000u,2000000000u,0u,0u,2100000000u};
constexpr uint64_t rate_max_10[]={0u,0u,260000000u,0u,625000000u,0u,0u,0u,0u,0u,0u};
constexpr uint64_t rate_max_13[]={0u,0u,200000000u,0u,300000000u,0u,312500000u,0u,0u,0u,0u};
constexpr uint64_t rate_max_16[]={0u,0u,615000000u,0u,1100000000u,0u,1600000000u,2000000000u,0u,0u,2100000000u};
constexpr uint64_t rate_max_17[]={0u,0u,615000000u,0u,1100000000u,0u,1600000000u,2000000000u,0u,0u,2100000000u};
constexpr uint64_t rate_max_cpuss[]={0u,0u,0u,300000000u,403000000u,0u,0u,533000000u,710666667u,0u,0u};
struct Data {const uint64_t *rate_max;int32_t primary;uint32_t class_count;uint32_t classes[2];uint32_t vote_register,vote_mask;};
constexpr Data clocks[]={
    {nullptr,-1,0u,{0u,0u},0x0u,0x0u}, // gcc_ddrss_gpu_axi_clk
    {rate_max_1,0,0u,{0u,0u},0x52020u,0x1u}, // gcc_gpll0
    {nullptr,-1,0u,{0u,0u},0x0u,0x0u}, // gcc_gpll0_out_even
    {nullptr,-1,0u,{0u,0u},0x0u,0x0u}, // gcc_gpu_gpll0_clk_src
    {nullptr,-1,0u,{0u,0u},0x0u,0x0u}, // gcc_gpu_gpll0_div_clk_src
    {nullptr,-1,0u,{0u,0u},0x0u,0x0u}, // gcc_gpu_memnoc_gfx_clk
    {nullptr,-1,0u,{0u,0u},0x0u,0x0u}, // gcc_gpu_snoc_dvm_gfx_clk
    {nullptr,-1,0u,{0u,0u},0x0u,0x0u}, // gpu_cc_ahb_clk
    {nullptr,-1,0u,{0u,0u},0x0u,0x0u}, // gpu_cc_cx_gmu_clk
    {nullptr,-1,0u,{0u,0u},0x0u,0x0u}, // gpu_cc_cxo_clk
    {rate_max_10,-1,2u,{1u,2u},0x0u,0x0u}, // gpu_cc_gmu_clk_src
    {nullptr,-1,0u,{0u,0u},0x0u,0x0u}, // gpu_cc_hlos1_vote_gpu_smmu_clk
    {nullptr,-1,0u,{0u,0u},0x0u,0x0u}, // gpu_cc_hub_aon_clk
    {rate_max_13,1,0u,{0u,0u},0x0u,0x0u}, // gpu_cc_hub_clk_src
    {nullptr,-1,0u,{0u,0u},0x0u,0x0u}, // gpu_cc_hub_cx_int_clk
    {nullptr,-1,0u,{0u,0u},0x0u,0x0u}, // gpu_cc_hub_div_clk_src
    {rate_max_16,3,0u,{0u,0u},0x0u,0x0u}, // gpu_cc_pll0
    {rate_max_17,2,0u,{0u,0u},0x0u,0x0u}, // gpu_cc_pll1
    {rate_max_cpuss,4,0u,{0u,0u},0u,0u}, // gcc_cpuss_ubwcp_clk_src, source vdd_cx_ao
    {rate_max_1,4,0u,{0u,0u},0x57020u,1u<<0}, // gcc_gpll0_ao
    {nullptr,-1,0u,{0u,0u},0u,0u}, // gcc_gpll0_out_even_ao
    {rate_max_1,4,0u,{0u,0u},0x57020u,1u<<1}, // gcc_gpll1_ao
    {rate_max_1,4,0u,{0u,0u},0x57020u,1u<<3}, // gcc_gpll3_ao
    {rate_max_1,4,0u,{0u,0u},0x57020u,1u<<4}, // gcc_gpll4_ao
    {rate_max_1,4,0u,{0u,0u},0x57020u,1u<<6}, // gcc_gpll6_ao
};
constexpr NativePll1Configuration probe_pll0={0x20u,0x44u,0x44u,0x4aaau,0x20485699u,0x182261u,0x82aa299cu,0x0u,0x5u,0x0u,0x3u,0x9000u,0x34u};
constexpr NativePll1Configuration probe_pll1={0x1bu,0x44u,0x44u,0x1555u,0x20485699u,0x182261u,0x82aa299cu,0x0u,0x5u,0x0u,0x3u,0x9000u,0x34u};
// Probe configurations are kept separately. clk_lucid_evo_pll_configure
// does not publish pll->config, so original prepare config cells remain NULL.
}
