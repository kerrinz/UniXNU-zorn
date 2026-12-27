/* SPDX-License-Identifier: GPL-2.0-only */
// Exact cached-source GCC supply metadata only; not a returned regulator or lease.
namespace ZornGen7GccSupplySource26 {
constexpr uint32_t groups[]={0u,1u},voters[]={1u,0u};
constexpr const char *ids[]={"vdd_cx_ao","vdd_mxa"};
constexpr size_t id_bytes[]={sizeof("vdd_cx_ao"),sizeof("vdd_mxa")};
constexpr const char *paths[]={"/soc/rsc@17a00000/drv@2/rpmh-regulator-cxlvl/regulator-pm-v8-s8-level-ao","/soc/rsc@17a00000/drv@2/rpmh-regulator-mxlvl/regulator-pm-v8-s3-level"};
constexpr size_t path_bytes[]={sizeof("/soc/rsc@17a00000/drv@2/rpmh-regulator-cxlvl/regulator-pm-v8-s8-level-ao"),sizeof("/soc/rsc@17a00000/drv@2/rpmh-regulator-mxlvl/regulator-pm-v8-s3-level")};
constexpr uint8_t digest[]={0x8c,0x37,0x12,0xd8,0x85,0x0a,0x3e,0xba,0x0c,0x53,0xd2,0x66,0xea,0x96,0x26,0x8f,0x3b,0x90,0x89,0x75,0xca,0xbe,0x9e,0x86,0x6b,0xcf,0x99,0x1d,0xbc,0xc8,0x38,0x2a};
bool admits(const uint8_t (&actual)[32]) {for(size_t i=0;i<32;++i)if(actual[i]!=digest[i])return false;return true;}
}
