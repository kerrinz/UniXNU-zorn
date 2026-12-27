// SPDX-License-Identifier: GPL-2.0-only
// Pinned pineapple.c QoS-box node/port order and qnoc-qos.c mainctl+8.
namespace ZornGen7IccQosSource26 {
struct Port {uint32_t offset,priority,urgent,disable;};
constexpr Port ports[]={
 {782344u,1u,0u,1u}, // alm_gpu_tcu
 {790536u,6u,0u,1u}, // alm_sys_tcu
 {806920u,1u,0u,1u}, // alm_ubwc_p_tcu
 {200712u,0u,1u,1u}, // qnm_gpu
 {462856u,0u,1u,1u}, // qnm_gpu
 {741384u,0u,1u,0u}, // qnm_lpass_gemnoc
 {208904u,0u,1u,0u}, // qnm_mnoc_hf
 {471048u,0u,1u,0u}, // qnm_mnoc_hf
 {217096u,0u,0u,0u}, // qnm_mnoc_sf
 {479240u,0u,0u,0u}, // qnm_mnoc_sf
 {225288u,0u,1u,1u}, // qnm_nsp_gemnoc
 {487432u,0u,1u,1u}, // qnm_nsp_gemnoc
 {749576u,2u,1u,0u}, // qnm_pcie
 {765960u,0u,1u,0u}, // qnm_snoc_sf
 {798728u,1u,1u,1u}, // qnm_ubwc_p
 {757768u,4u,0u,1u}, // xm_gic
};
constexpr size_t port_count=sizeof(ports)/sizeof(*ports);
}
