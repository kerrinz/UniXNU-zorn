// SPDX-License-Identifier: GPL-2.0-only
// Exact fixed MiCode source HLOS GPU startup projection; not full OEM7-voter probe.
namespace ZornGen7IccHlosSource26 {
struct Node {const char *name;uint32_t id,provider;uint16_t channels,buswidth,scaleNum,scaleDen;bool clock,toggle,qos;const uint32_t *links;size_t linkCount;};
struct Bcm {const char *name;uint32_t provider,enable,perf;uint64_t scale;bool keepalive,early,qosProxy;const size_t *nodes;size_t count;};
constexpr uint32_t links_0[]={559u,561u};
constexpr uint32_t links_1[]={559u,561u};
constexpr uint32_t links_2[]={559u,561u};
constexpr uint32_t links_3[]={559u,561u,568u};
constexpr uint32_t links_4[]={559u,561u};
constexpr uint32_t links_5[]={559u,561u,568u};
constexpr uint32_t links_6[]={559u,561u,568u};
constexpr uint32_t links_7[]={559u,561u};
constexpr uint32_t links_8[]={559u,561u};
constexpr uint32_t links_9[]={559u,561u,568u};
constexpr uint32_t links_10[]={559u,561u};
constexpr uint32_t links_11[]={559u,561u,568u};
constexpr uint32_t links_12[]={561u};
constexpr uint32_t links_13[]={561u};
constexpr uint32_t links_14[]={15u};
constexpr uint32_t links_15[]={4u};
constexpr uint32_t links_16[]={16u};
constexpr uint32_t links_17[]={512u};
constexpr uint32_t links_18[]={0u};
constexpr uint32_t display_links_qnm_gemnoc_cnoc[]={515u,532u,533u,552u,570u,571u,572u,579u,581u};
constexpr uint32_t display_links_qnm_gemnoc_pcie[]={584u};
constexpr uint32_t display_links_qhs_aoss[]={0u};
constexpr uint32_t display_links_qhs_ipa[]={0u};
constexpr uint32_t display_links_qhs_ipc_router[]={0u};
constexpr uint32_t display_links_qhs_tme_cfg[]={0u};
constexpr uint32_t display_links_qss_apss[]={0u};
constexpr uint32_t display_links_qss_cfg[]={35u};
constexpr uint32_t display_links_qss_ddrss_cfg[]={0u};
constexpr uint32_t display_links_qxs_imem[]={0u};
constexpr uint32_t display_links_srvc_cnoc_main[]={0u};
constexpr uint32_t display_links_xs_pcie_0[]={0u};
constexpr uint32_t display_links_qsm_cfg[]={513u,514u,516u,517u,518u,519u,520u,521u,522u,523u,524u,525u,526u,527u,528u,529u,530u,531u,534u,535u,536u,537u,538u,539u,540u,541u,542u,543u,544u,545u,546u,547u,548u,549u,550u,551u,553u,554u,555u,556u,573u,574u,575u,580u,585u,586u};
constexpr uint32_t display_links_qhs_ahb2phy0[]={0u};
constexpr uint32_t display_links_qhs_ahb2phy1[]={0u};
constexpr uint32_t display_links_qhs_camera_cfg[]={0u};
constexpr uint32_t display_links_qhs_clk_ctl[]={0u};
constexpr uint32_t display_links_qhs_cpr_cx[]={0u};
constexpr uint32_t display_links_qhs_cpr_hmx[]={0u};
constexpr uint32_t display_links_qhs_cpr_mmcx[]={0u};
constexpr uint32_t display_links_qhs_cpr_mxa[]={0u};
constexpr uint32_t display_links_qhs_cpr_mxc[]={0u};
constexpr uint32_t display_links_qhs_cpr_nspcx[]={0u};
constexpr uint32_t display_links_qhs_crypto0_cfg[]={0u};
constexpr uint32_t display_links_qhs_cx_rdpm[]={0u};
constexpr uint32_t display_links_qhs_display_cfg[]={0u};
constexpr uint32_t display_links_qhs_gpuss_cfg[]={0u};
constexpr uint32_t display_links_qhs_i2c[]={0u};
constexpr uint32_t display_links_qhs_i3c_ibi0_cfg[]={0u};
constexpr uint32_t display_links_qhs_i3c_ibi1_cfg[]={0u};
constexpr uint32_t display_links_qhs_imem_cfg[]={0u};
constexpr uint32_t display_links_qhs_mss_cfg[]={0u};
constexpr uint32_t display_links_qhs_mx_2_rdpm[]={0u};
constexpr uint32_t display_links_qhs_mx_rdpm[]={0u};
constexpr uint32_t display_links_qhs_pcie0_cfg[]={0u};
constexpr uint32_t display_links_qhs_pcie1_cfg[]={0u};
constexpr uint32_t display_links_qhs_pcie_rscc[]={0u};
constexpr uint32_t display_links_qhs_pdm[]={0u};
constexpr uint32_t display_links_qhs_prng[]={0u};
constexpr uint32_t display_links_qhs_qdss_cfg[]={0u};
constexpr uint32_t display_links_qhs_qspi[]={0u};
constexpr uint32_t display_links_qhs_qup02[]={0u};
constexpr uint32_t display_links_qhs_qup1[]={0u};
constexpr uint32_t display_links_qhs_qup2[]={0u};
constexpr uint32_t display_links_qhs_sdc2[]={0u};
constexpr uint32_t display_links_qhs_sdc4[]={0u};
constexpr uint32_t display_links_qhs_spss_cfg[]={0u};
constexpr uint32_t display_links_qhs_tcsr[]={0u};
constexpr uint32_t display_links_qhs_tlmm[]={0u};
constexpr uint32_t display_links_qhs_ufs_mem_cfg[]={0u};
constexpr uint32_t display_links_qhs_usb3_0[]={0u};
constexpr uint32_t display_links_qhs_venus_cfg[]={0u};
constexpr uint32_t display_links_qhs_vsense_ctrl_cfg[]={0u};
constexpr uint32_t display_links_qss_mnoc_cfg[]={36u};
constexpr uint32_t display_links_qss_nsp_qtb_cfg[]={0u};
constexpr uint32_t display_links_qss_pcie_anoc_cfg[]={37u};
constexpr uint32_t display_links_srvc_cnoc_cfg[]={0u};
constexpr uint32_t display_links_xs_qdss_stm[]={0u};
constexpr uint32_t display_links_xs_sys_tcu_cfg[]={0u};
constexpr Node nodes[]={
 {"alm_gpu_tcu",0u,0u,1u,8u,0u,0u,false,false,true,links_0,2},
 {"alm_sys_tcu",1u,0u,1u,8u,0u,0u,false,false,true,links_1,2},
 {"alm_ubwc_p_tcu",2u,0u,1u,8u,0u,0u,false,false,true,links_2,2},
 {"chm_apps",3u,0u,3u,32u,0u,0u,false,false,false,links_3,3},
 {"qnm_gpu",17u,0u,2u,32u,0u,0u,false,false,true,links_4,2},
 {"qnm_lpass_gemnoc",18u,0u,1u,16u,0u,0u,false,false,true,links_5,3},
 {"qnm_mdsp",22u,0u,1u,16u,0u,0u,false,false,false,links_6,3},
 {"qnm_mnoc_hf",23u,0u,2u,32u,0u,0u,false,false,true,links_7,2},
 {"qnm_mnoc_sf",24u,0u,2u,32u,0u,0u,false,false,true,links_8,2},
 {"qnm_nsp_gemnoc",26u,0u,2u,32u,0u,0u,false,false,true,links_9,3},
 {"qnm_pcie",27u,0u,1u,16u,0u,0u,false,false,true,links_10,2},
 {"qnm_snoc_sf",28u,0u,1u,16u,0u,0u,false,false,true,links_11,3},
 {"qnm_ubwc_p",29u,0u,1u,32u,15u,10u,true,false,true,links_12,1},
 {"xm_gic",46u,0u,1u,8u,0u,0u,false,false,true,links_13,1},
 {"qns_gem_noc_cnoc",559u,0u,1u,16u,0u,0u,false,false,false,links_14,1},
 {"qns_llcc",561u,0u,4u,16u,0u,0u,false,false,false,links_15,1},
 {"qns_pcie",568u,0u,1u,8u,0u,0u,false,false,false,links_16,1},
 {"llcc_mc",4u,1u,4u,4u,0u,0u,false,false,false,links_17,1},
 {"ebi",512u,1u,4u,4u,0u,0u,false,false,false,links_18,0},
 {"qnm_gemnoc_cnoc",15u,2u,1u,16u,0u,0u,false,false,false,display_links_qnm_gemnoc_cnoc,9},
 {"qnm_gemnoc_pcie",16u,2u,1u,8u,0u,0u,false,false,false,display_links_qnm_gemnoc_pcie,1},
 {"qhs_aoss",515u,2u,1u,4u,0u,0u,false,false,false,display_links_qhs_aoss,0},
 {"qhs_ipa",532u,2u,1u,4u,0u,0u,false,false,false,display_links_qhs_ipa,0},
 {"qhs_ipc_router",533u,2u,1u,4u,0u,0u,false,false,false,display_links_qhs_ipc_router,0},
 {"qhs_tme_cfg",552u,2u,1u,4u,0u,0u,false,false,false,display_links_qhs_tme_cfg,0},
 {"qss_apss",570u,2u,1u,4u,0u,0u,false,false,false,display_links_qss_apss,0},
 {"qss_cfg",571u,2u,1u,4u,0u,0u,false,false,false,display_links_qss_cfg,1},
 {"qss_ddrss_cfg",572u,2u,1u,4u,0u,0u,false,false,false,display_links_qss_ddrss_cfg,0},
 {"qxs_imem",579u,2u,1u,8u,0u,0u,false,false,false,display_links_qxs_imem,0},
 {"srvc_cnoc_main",581u,2u,1u,4u,0u,0u,false,false,false,display_links_srvc_cnoc_main,0},
 {"xs_pcie_0",584u,2u,1u,8u,0u,0u,false,false,false,display_links_xs_pcie_0,0},
 {"qsm_cfg",35u,3u,1u,4u,0u,0u,false,false,false,display_links_qsm_cfg,46},
 {"qhs_ahb2phy0",513u,3u,1u,4u,0u,0u,false,false,false,display_links_qhs_ahb2phy0,0},
 {"qhs_ahb2phy1",514u,3u,1u,4u,0u,0u,false,false,false,display_links_qhs_ahb2phy1,0},
 {"qhs_camera_cfg",516u,3u,1u,4u,0u,0u,false,false,false,display_links_qhs_camera_cfg,0},
 {"qhs_clk_ctl",517u,3u,1u,4u,0u,0u,false,false,false,display_links_qhs_clk_ctl,0},
 {"qhs_cpr_cx",518u,3u,1u,4u,0u,0u,false,false,false,display_links_qhs_cpr_cx,0},
 {"qhs_cpr_hmx",519u,3u,1u,4u,0u,0u,false,false,false,display_links_qhs_cpr_hmx,0},
 {"qhs_cpr_mmcx",520u,3u,1u,4u,0u,0u,false,false,false,display_links_qhs_cpr_mmcx,0},
 {"qhs_cpr_mxa",521u,3u,1u,4u,0u,0u,false,false,false,display_links_qhs_cpr_mxa,0},
 {"qhs_cpr_mxc",522u,3u,1u,4u,0u,0u,false,false,false,display_links_qhs_cpr_mxc,0},
 {"qhs_cpr_nspcx",523u,3u,1u,4u,0u,0u,false,false,false,display_links_qhs_cpr_nspcx,0},
 {"qhs_crypto0_cfg",524u,3u,1u,4u,0u,0u,false,false,false,display_links_qhs_crypto0_cfg,0},
 {"qhs_cx_rdpm",525u,3u,1u,4u,0u,0u,false,false,false,display_links_qhs_cx_rdpm,0},
 {"qhs_display_cfg",526u,3u,1u,4u,0u,0u,false,false,false,display_links_qhs_display_cfg,0},
 {"qhs_gpuss_cfg",527u,3u,1u,8u,0u,0u,false,false,false,display_links_qhs_gpuss_cfg,0},
 {"qhs_i2c",528u,3u,1u,4u,0u,0u,false,false,false,display_links_qhs_i2c,0},
 {"qhs_i3c_ibi0_cfg",529u,3u,1u,4u,0u,0u,false,false,false,display_links_qhs_i3c_ibi0_cfg,0},
 {"qhs_i3c_ibi1_cfg",530u,3u,1u,4u,0u,0u,false,false,false,display_links_qhs_i3c_ibi1_cfg,0},
 {"qhs_imem_cfg",531u,3u,1u,4u,0u,0u,false,false,false,display_links_qhs_imem_cfg,0},
 {"qhs_mss_cfg",534u,3u,1u,4u,0u,0u,false,false,false,display_links_qhs_mss_cfg,0},
 {"qhs_mx_2_rdpm",535u,3u,1u,4u,0u,0u,false,false,false,display_links_qhs_mx_2_rdpm,0},
 {"qhs_mx_rdpm",536u,3u,1u,4u,0u,0u,false,false,false,display_links_qhs_mx_rdpm,0},
 {"qhs_pcie0_cfg",537u,3u,1u,4u,0u,0u,false,false,false,display_links_qhs_pcie0_cfg,0},
 {"qhs_pcie1_cfg",538u,3u,1u,4u,0u,0u,false,false,false,display_links_qhs_pcie1_cfg,0},
 {"qhs_pcie_rscc",539u,3u,1u,4u,0u,0u,false,false,false,display_links_qhs_pcie_rscc,0},
 {"qhs_pdm",540u,3u,1u,4u,0u,0u,false,false,false,display_links_qhs_pdm,0},
 {"qhs_prng",541u,3u,1u,4u,0u,0u,false,false,false,display_links_qhs_prng,0},
 {"qhs_qdss_cfg",542u,3u,1u,4u,0u,0u,false,false,false,display_links_qhs_qdss_cfg,0},
 {"qhs_qspi",543u,3u,1u,4u,0u,0u,false,false,false,display_links_qhs_qspi,0},
 {"qhs_qup02",544u,3u,1u,4u,0u,0u,false,false,false,display_links_qhs_qup02,0},
 {"qhs_qup1",545u,3u,1u,4u,0u,0u,false,false,false,display_links_qhs_qup1,0},
 {"qhs_qup2",546u,3u,1u,4u,0u,0u,false,false,false,display_links_qhs_qup2,0},
 {"qhs_sdc2",547u,3u,1u,4u,0u,0u,false,false,false,display_links_qhs_sdc2,0},
 {"qhs_sdc4",548u,3u,1u,4u,0u,0u,false,false,false,display_links_qhs_sdc4,0},
 {"qhs_spss_cfg",549u,3u,1u,4u,0u,0u,false,false,false,display_links_qhs_spss_cfg,0},
 {"qhs_tcsr",550u,3u,1u,4u,0u,0u,false,false,false,display_links_qhs_tcsr,0},
 {"qhs_tlmm",551u,3u,1u,4u,0u,0u,false,false,false,display_links_qhs_tlmm,0},
 {"qhs_ufs_mem_cfg",553u,3u,1u,4u,0u,0u,false,false,false,display_links_qhs_ufs_mem_cfg,0},
 {"qhs_usb3_0",554u,3u,1u,4u,0u,0u,false,false,false,display_links_qhs_usb3_0,0},
 {"qhs_venus_cfg",555u,3u,1u,4u,0u,0u,false,false,false,display_links_qhs_venus_cfg,0},
 {"qhs_vsense_ctrl_cfg",556u,3u,1u,4u,0u,0u,false,false,false,display_links_qhs_vsense_ctrl_cfg,0},
 {"qss_mnoc_cfg",573u,3u,1u,4u,0u,0u,false,false,false,display_links_qss_mnoc_cfg,1},
 {"qss_nsp_qtb_cfg",574u,3u,1u,4u,0u,0u,false,false,false,display_links_qss_nsp_qtb_cfg,0},
 {"qss_pcie_anoc_cfg",575u,3u,1u,4u,0u,0u,false,false,false,display_links_qss_pcie_anoc_cfg,1},
 {"srvc_cnoc_cfg",580u,3u,1u,4u,0u,0u,false,false,false,display_links_srvc_cnoc_cfg,0},
 {"xs_qdss_stm",585u,3u,1u,4u,0u,0u,false,false,false,display_links_xs_qdss_stm,0},
 {"xs_sys_tcu_cfg",586u,3u,1u,8u,0u,0u,false,false,false,display_links_xs_sys_tcu_cfg,0},
};
constexpr size_t bcm_nodes_0[]={15u};
constexpr size_t bcm_nodes_1[]={0u,1u,2u,3u,4u,6u,7u,8u,9u,10u,11u,12u,13u,14u,16u};
constexpr size_t bcm_nodes_2[]={18u};
constexpr size_t bcm_nodes_3[]={18u};
constexpr size_t display_members_CN0[]={31u,32u,33u,34u,35u,36u,37u,38u,39u,40u,41u,42u,43u,45u,47u,48u,49u,50u,51u,52u,53u,54u,55u,56u,57u,58u,59u,63u,64u,65u,66u,67u,68u,69u,70u,71u,72u,73u,74u,75u,76u,77u,19u,20u,21u,22u,23u,24u,25u,26u,27u,28u,29u,30u};
constexpr size_t display_members_CN1[]={44u,46u,60u,61u,62u};
constexpr Bcm bcms[]={
 {"SH0",0u,0u,0u,0u,true,false,false,bcm_nodes_0,1},
 {"SH1",0u,1u,0u,0u,false,false,true,bcm_nodes_1,15},
 {"ACV",1u,1u,2u,0u,false,false,false,bcm_nodes_2,1},
 {"MC0",1u,0u,0u,0u,true,false,false,bcm_nodes_3,1},
 {"CN0",2u,1u,0u,0u,true,false,false,display_members_CN0,54},
 {"CN1",3u,0u,0u,0u,false,false,false,display_members_CN1,5},
};
constexpr uint32_t gpu_path[]={17u,561u,4u,512u};
// Actual K80 QTB interconnect:MASTER_GPU_TCU -> SLAVE_LLCC -> MASTER_LLCC -> EBI1.
constexpr uint32_t tbu_path[]={0u,561u,4u,512u};
constexpr size_t tbu_path_count=sizeof(tbu_path)/sizeof(*tbu_path);
constexpr uint32_t display_path[]={3u,559u,15u,571u,35u,526u};
constexpr uint32_t bcm_provider_masks[]={1u,1u,2u,2u,12u,8u};
constexpr size_t provider_count=4,node_count=78,bcm_count=6,max_bcm_members=54,path_count=4;
constexpr size_t display_path_count=6,gpu_startup_bcm_count=4;
constexpr size_t gpu_startup_provider_count=2,gpu_startup_node_count=19;
}
