/* SPDX-License-Identifier: GPL-2.0-only */
namespace ZornGen7SmmuFwspecSource26 {
struct Property {const char *key;const uint8_t *bytes;size_t count;};
struct Node {const char *path;const Property *properties;size_t count;};
constexpr uint8_t data_0_0[]={113,99,111,109,44,113,115,109,109,117,45,118,53,48,48,0,113,99,111,109,44,97,100,114,101,110,111,45,115,109,109,117,0};
constexpr uint8_t data_0_1[]={21,5,0,0};
constexpr uint8_t data_0_2[]={2,0,0,0};
constexpr uint8_t option_0[]={0};
constexpr uint8_t option_1[]={0};
constexpr uint8_t option_2[]={0,0,0,0,255,3,0,0,43,3,0,0};
constexpr uint8_t controller_irq_0[]={0,0,0,0,161,2,0,0,4,0,0,0,0,0,0,0,165,2,0,0,4,0,0,0,0,0,0,0,166,2,0,0,4,0,0,0,0,0,0,0,167,2,0,0,4,0,0,0,0,0,0,0,168,2,0,0,4,0,0,0,0,0,0,0,169,2,0,0,4,0,0,0,0,0,0,0,170,2,0,0,4,0,0,0,0,0,0,0,171,2,0,0,4,0,0,0,0,0,0,0,172,2,0,0,4,0,0,0,0,0,0,0,173,2,0,0,4,0,0,0,0,0,0,0,174,2,0,0,4,0,0,0,0,0,0,0,175,2,0,0,4,0,0,0,0,0,0,0,166,1,0,0,4,0,0,0,0,0,0,0,220,1,0,0,4,0,0,0,0,0,0,0,62,2,0,0,4,0,0,0,0,0,0,0,63,2,0,0,4,0,0,0,0,0,0,0,64,2,0,0,4,0,0,0,0,0,0,0,65,2,0,0,4,0,0,0,0,0,0,0,147,2,0,0,4,0,0,0,0,0,0,0,149,2,0,0,4,0,0,0,0,0,0,0,152,2,0,0,4,0,0,0,0,0,0,0,153,2,0,0,4,0,0,0,0,0,0,0,154,2,0,0,4,0,0,0,0,0,0,0,156,2,0,0,4,0,0,0,0,0,0,0,157,2,0,0,4,0,0,0,0,0,0,0,187,2,0,0,4,0,0,0};
constexpr uint8_t controller_irq_1[]={1,0,0,0};
constexpr Property properties_0[]={
{"compatible",data_0_0,33u},
{"phandle",data_0_1,4u},
{"#iommu-cells",data_0_2,4u},
{"qcom,use-3-lvl-tables",option_0,0u},
{"dma-coherent",option_1,0u},
{"qcom,actlr",option_2,12u},
{"interrupts",controller_irq_0,312u},
{"#global-interrupts",controller_irq_1,4u},
};
constexpr uint8_t data_1_0[]={113,99,111,109,44,107,103,115,108,45,115,109,109,117,45,118,50,0};
constexpr uint8_t data_1_1[]={22,5,0,0};
constexpr Property properties_1[]={
{"compatible",data_1_0,18u},
{"phandle",data_1_1,4u},
};
constexpr uint8_t data_2_0[]={113,99,111,109,44,115,109,109,117,45,107,103,115,108,45,99,98,0};
constexpr uint8_t data_2_1[]={23,5,0,0};
constexpr uint8_t data_2_2[]={21,5,0,0,0,0,0,0,0,0,0,0};
constexpr uint8_t domain_dma_2[]={100,105,115,97,98,108,101,100,0};
constexpr Property properties_2[]={
{"compatible",data_2_0,18u},
{"phandle",data_2_1,4u},
{"iommus",data_2_2,12u},
{"qcom,iommu-dma",domain_dma_2,9u},
};
constexpr uint8_t data_3_0[]={113,99,111,109,44,115,109,109,117,45,107,103,115,108,45,99,98,0};
constexpr uint8_t data_3_1[]={24,5,0,0};
constexpr uint8_t data_3_2[]={21,5,0,0,1,0,0,0,0,0,0,0};
constexpr uint8_t domain_dma_3[]={100,105,115,97,98,108,101,100,0};
constexpr Property properties_3[]={
{"compatible",data_3_0,18u},
{"phandle",data_3_1,4u},
{"iommus",data_3_2,12u},
{"qcom,iommu-dma",domain_dma_3,9u},
};
constexpr uint8_t data_4_0[]={113,99,111,109,44,115,109,109,117,45,107,103,115,108,45,99,98,0};
constexpr uint8_t data_4_1[]={25,5,0,0};
constexpr uint8_t data_4_2[]={21,5,0,0,2,0,0,0,0,0,0,0};
constexpr uint8_t domain_dma_4[]={100,105,115,97,98,108,101,100,0};
constexpr Property properties_4[]={
{"compatible",data_4_0,18u},
{"phandle",data_4_1,4u},
{"iommus",data_4_2,12u},
{"qcom,iommu-dma",domain_dma_4,9u},
};
constexpr uint8_t data_5_0[]={113,99,111,109,44,103,101,110,55,45,103,109,117,0};
constexpr uint8_t data_5_1[]={4,0,0,0};
constexpr uint8_t data_5_2[]={21,5,0,0,5,0,0,0,0,0,0,0};
constexpr uint8_t domain_dma_5[]={100,105,115,97,98,108,101,100,0};
constexpr Property properties_5[]={
{"compatible",data_5_0,14u},
{"phandle",data_5_1,4u},
{"iommus",data_5_2,12u},
{"qcom,iommu-dma",domain_dma_5,9u},
};
constexpr Node nodes[]={
{"/arm-io/gpu-smmu",properties_0,8u},
{"/arm-io/kgsl-iommu",properties_1,2u},
{"/arm-io/kgsl-iommu/gfx3d_user",properties_2,4u},
{"/arm-io/kgsl-iommu/gfx3d_lpac",properties_3,4u},
{"/arm-io/kgsl-iommu/gfx3d_secure",properties_4,4u},
{"/arm-io/gmu",properties_5,4u},
};
constexpr size_t ordinary_indices[]={2,3,5};
constexpr const char *controller_absent[]={"qcom,ignore-numpagendxb","qcom,num-context-banks-override","qcom,num-smr-override","qcom,handoff-smrs","qcom,multi-match-handoff-smr"};
}
