/* SPDX-License-Identifier: GPL-2.0-only */
namespace ZornGen7CxNativeInput26 {
struct Property {const char *key;const uint8_t *bytes;size_t count;};
struct Node {const char *path;const Property *properties;size_t count;};
constexpr uint8_t data_0_0[]={115,121,115,99,111,110,0};
constexpr uint8_t data_0_1[]={51,100,57,57,49,54,56,0};
constexpr uint8_t data_0_2[]={115,121,115,99,111,110,0};
constexpr uint8_t data_0_3[]={104,145,217,3,0,0,0,0,4,0,0,0,0,0,0,0};
constexpr uint8_t data_0_4[]={16,0,0,0};
constexpr Property properties_0[]={
{"name",data_0_0,7u},
{"AAPL,unit-string",data_0_1,8u},
{"compatible",data_0_2,7u},
{"reg",data_0_3,16u},
{"phandle",data_0_4,4u},
};
constexpr uint8_t data_1_0[]={113,99,111,109,44,103,100,115,99,0};
constexpr uint8_t data_1_1[]={51,100,57,57,49,48,56,0};
constexpr uint8_t data_1_2[]={113,99,111,109,44,103,100,115,99,0};
constexpr uint8_t data_1_3[]={8,145,217,3,0,0,0,0,4,0,0,0,0,0,0,0};
constexpr uint8_t data_1_4[]={103,112,117,95,99,99,95,99,120,95,103,100,115,99,0};
constexpr uint8_t data_1_5[]={16,0,0,0};
constexpr uint8_t data_1_6[]={0};
constexpr uint8_t data_1_7[]={8,0,0,0};
constexpr uint8_t data_1_8[]={0};
constexpr uint8_t data_1_9[]={111,107,0};
constexpr uint8_t data_1_10[]={2,0,0,0,34,0,0,0};
constexpr uint8_t data_1_11[]={210,0,0,0};
constexpr uint8_t data_1_12[]={17,0,0,0};
constexpr Property properties_1[]={
{"name",data_1_0,10u},
{"AAPL,unit-string",data_1_1,8u},
{"compatible",data_1_2,10u},
{"reg",data_1_3,16u},
{"regulator-name",data_1_4,15u},
{"hw-ctrl-addr",data_1_5,4u},
{"qcom,no-status-check-on-disable",data_1_6,0u},
{"qcom,clk-dis-wait-val",data_1_7,4u},
{"qcom,retain-regs",data_1_8,0u},
{"status",data_1_9,3u},
{"clocks",data_1_10,8u},
{"parent-supply",data_1_11,4u},
{"phandle",data_1_12,4u},
};
constexpr Node nodes[]={
{"/soc/syscon@3d99168",properties_0,sizeof(properties_0)/sizeof(properties_0[0])},
{"/soc/qcom,gdsc@3d99108",properties_1,sizeof(properties_1)/sizeof(properties_1[0])},
};
constexpr const char *gmu_path="/arm-io/gmu@2D68000";
constexpr uint32_t cx_phandle=17u,parent_phandle=210u;
}
