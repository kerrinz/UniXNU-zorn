/* SPDX-License-Identifier: GPL-2.0-only */
// Generated ONLY from the four SHA-qualified archived source FDTs. All four
// agree on this resolved clock projection. No live/installed variant chosen,
// frequency/rail/register/geometry policy, hardware or provider result encoded.
namespace ZornGen7StockClockGraph {
struct Spec {size_t provider;const uint32_t *arguments;size_t count;};
struct Node {
    const char *path;size_t path_bytes;int32_t parent;
    ZornGen7Clock::ClockPropertyState clocks_state,ranges_state;
    uint32_t cells;const char *const *names;const size_t *name_bytes;size_t name_count;
    size_t spec_start,spec_count;
};
constexpr const char *names_2[]={"bi_tcxo","bi_tcxo_ao","pcie_0_pipe_clk","pcie_1_phy_aux_clk","pcie_1_pipe_clk","sleep_clk","ufs_phy_rx_symbol_0_clk","ufs_phy_rx_symbol_1_clk","ufs_phy_tx_symbol_0_clk","usb3_phy_wrapper_gcc_usb30_pipe_clk"};
constexpr size_t name_bytes_2[]={sizeof("bi_tcxo"),sizeof("bi_tcxo_ao"),sizeof("pcie_0_pipe_clk"),sizeof("pcie_1_phy_aux_clk"),sizeof("pcie_1_pipe_clk"),sizeof("sleep_clk"),sizeof("ufs_phy_rx_symbol_0_clk"),sizeof("ufs_phy_rx_symbol_1_clk"),sizeof("ufs_phy_tx_symbol_0_clk"),sizeof("usb3_phy_wrapper_gcc_usb30_pipe_clk")};
constexpr const char *names_3[]={"bi_tcxo","gpll0_out_main","gpll0_out_main_div"};
constexpr size_t name_bytes_3[]={sizeof("bi_tcxo"),sizeof("gpll0_out_main"),sizeof("gpll0_out_main_div")};
constexpr const char *names_5[]={"gmu_clk","cxo_clk","axi_clk","memnoc_clk","ahb_clk","hub_clk"};
constexpr size_t name_bytes_5[]={sizeof("gmu_clk"),sizeof("cxo_clk"),sizeof("axi_clk"),sizeof("memnoc_clk"),sizeof("ahb_clk"),sizeof("hub_clk")};
constexpr uint32_t arguments_0[]={0u};
constexpr uint32_t arguments_1[]={1u};
constexpr uint32_t arguments_10[]={0u};
constexpr uint32_t arguments_11[]={35u};
constexpr uint32_t arguments_12[]={36u};
constexpr uint32_t arguments_13[]={4u};
constexpr uint32_t arguments_14[]={6u};
constexpr uint32_t arguments_15[]={14u};
constexpr uint32_t arguments_16[]={37u};
constexpr uint32_t arguments_17[]={0u};
constexpr uint32_t arguments_18[]={21u};
constexpr Spec specs[]={
    {16u,arguments_0,1u},
    {16u,arguments_1,1u},
    {7u,nullptr,0u},
    {8u,nullptr,0u},
    {9u,nullptr,0u},
    {10u,nullptr,0u},
    {11u,nullptr,0u},
    {12u,nullptr,0u},
    {13u,nullptr,0u},
    {14u,nullptr,0u},
    {16u,arguments_10,1u},
    {2u,arguments_11,1u},
    {2u,arguments_12,1u},
    {3u,arguments_13,1u},
    {3u,arguments_14,1u},
    {2u,arguments_15,1u},
    {2u,arguments_16,1u},
    {3u,arguments_17,1u},
    {3u,arguments_18,1u},
};
// cells=0 on non-provider ancestors is an unused field, not a claim of
// #clock-cells. Every actual specifier targets an observed #clock-cells property.
constexpr Node nodes[]={
    {"/",sizeof("/"),-1,ZornGen7Clock::ClockPropertyState::Absent,ZornGen7Clock::ClockPropertyState::Absent,0u,nullptr,nullptr,0u,0u,0u},
    {"/soc",sizeof("/soc"),0,ZornGen7Clock::ClockPropertyState::Absent,ZornGen7Clock::ClockPropertyState::Absent,0u,nullptr,nullptr,0u,0u,0u},
    {"/soc/clock-controller@100000",sizeof("/soc/clock-controller@100000"),1,ZornGen7Clock::ClockPropertyState::Present,ZornGen7Clock::ClockPropertyState::Absent,1u,names_2,name_bytes_2,10u,0u,10u},
    {"/soc/clock-controller@3d90000",sizeof("/soc/clock-controller@3d90000"),1,ZornGen7Clock::ClockPropertyState::Present,ZornGen7Clock::ClockPropertyState::Absent,1u,names_3,name_bytes_3,3u,10u,3u},
    {"/soc/clocks",sizeof("/soc/clocks"),1,ZornGen7Clock::ClockPropertyState::Absent,ZornGen7Clock::ClockPropertyState::Absent,0u,nullptr,nullptr,0u,13u,0u},
    {"/soc/qcom,gmu@3d69000",sizeof("/soc/qcom,gmu@3d69000"),1,ZornGen7Clock::ClockPropertyState::Present,ZornGen7Clock::ClockPropertyState::Absent,0u,names_5,name_bytes_5,6u,13u,6u},
    {"/soc/rsc@17a00000",sizeof("/soc/rsc@17a00000"),1,ZornGen7Clock::ClockPropertyState::Absent,ZornGen7Clock::ClockPropertyState::Absent,0u,nullptr,nullptr,0u,19u,0u},
    {"/soc/clocks/pcie_0_pipe_clk",sizeof("/soc/clocks/pcie_0_pipe_clk"),4,ZornGen7Clock::ClockPropertyState::Absent,ZornGen7Clock::ClockPropertyState::Absent,0u,nullptr,nullptr,0u,19u,0u},
    {"/soc/clocks/pcie_1_phy_aux_clk",sizeof("/soc/clocks/pcie_1_phy_aux_clk"),4,ZornGen7Clock::ClockPropertyState::Absent,ZornGen7Clock::ClockPropertyState::Absent,0u,nullptr,nullptr,0u,19u,0u},
    {"/soc/clocks/pcie_1_pipe_clk",sizeof("/soc/clocks/pcie_1_pipe_clk"),4,ZornGen7Clock::ClockPropertyState::Absent,ZornGen7Clock::ClockPropertyState::Absent,0u,nullptr,nullptr,0u,19u,0u},
    {"/soc/clocks/sleep_clk",sizeof("/soc/clocks/sleep_clk"),4,ZornGen7Clock::ClockPropertyState::Absent,ZornGen7Clock::ClockPropertyState::Absent,0u,nullptr,nullptr,0u,19u,0u},
    {"/soc/clocks/ufs_phy_rx_symbol_0_clk",sizeof("/soc/clocks/ufs_phy_rx_symbol_0_clk"),4,ZornGen7Clock::ClockPropertyState::Absent,ZornGen7Clock::ClockPropertyState::Absent,0u,nullptr,nullptr,0u,19u,0u},
    {"/soc/clocks/ufs_phy_rx_symbol_1_clk",sizeof("/soc/clocks/ufs_phy_rx_symbol_1_clk"),4,ZornGen7Clock::ClockPropertyState::Absent,ZornGen7Clock::ClockPropertyState::Absent,0u,nullptr,nullptr,0u,19u,0u},
    {"/soc/clocks/ufs_phy_tx_symbol_0_clk",sizeof("/soc/clocks/ufs_phy_tx_symbol_0_clk"),4,ZornGen7Clock::ClockPropertyState::Absent,ZornGen7Clock::ClockPropertyState::Absent,0u,nullptr,nullptr,0u,19u,0u},
    {"/soc/clocks/usb3_phy_wrapper_gcc_usb30_pipe_clk",sizeof("/soc/clocks/usb3_phy_wrapper_gcc_usb30_pipe_clk"),4,ZornGen7Clock::ClockPropertyState::Absent,ZornGen7Clock::ClockPropertyState::Absent,0u,nullptr,nullptr,0u,19u,0u},
    {"/soc/rsc@17a00000/drv@2",sizeof("/soc/rsc@17a00000/drv@2"),6,ZornGen7Clock::ClockPropertyState::Absent,ZornGen7Clock::ClockPropertyState::Absent,0u,nullptr,nullptr,0u,19u,0u},
    {"/soc/rsc@17a00000/drv@2/clock-controller",sizeof("/soc/rsc@17a00000/drv@2/clock-controller"),15,ZornGen7Clock::ClockPropertyState::Absent,ZornGen7Clock::ClockPropertyState::Absent,1u,nullptr,nullptr,0u,19u,0u},
};
constexpr size_t node_count=sizeof(nodes)/sizeof(nodes[0]),spec_count=sizeof(specs)/sizeof(specs[0]);
constexpr size_t rpmh=16u;
constexpr size_t gcc=2u;
constexpr size_t gpucc=3u;
constexpr size_t gmu=5u;
}
