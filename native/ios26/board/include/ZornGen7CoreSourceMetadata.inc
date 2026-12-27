/* SPDX-License-Identifier: GPL-2.0-only */
namespace ZornGen7CoreSourceMetadata {
struct Core {int32_t min_value,max_value;uint32_t valid_ops;bool apply_uV;
    const char *path;size_t path_bytes;const char *upstream;bool has_proxy;};
constexpr Core group0[]={
    {16,65535,9u,true,"/soc/rsc@17a00000/drv@2/rpmh-regulator-cxlvl/regulator-pm-v8-s8-level",sizeof("/soc/rsc@17a00000/drv@2/rpmh-regulator-cxlvl/regulator-pm-v8-s8-level"),nullptr,true},
    {16,65535,9u,true,"/soc/rsc@17a00000/drv@2/rpmh-regulator-cxlvl/regulator-pm-v8-s8-level-ao",sizeof("/soc/rsc@17a00000/drv@2/rpmh-regulator-cxlvl/regulator-pm-v8-s8-level-ao"),nullptr,false},
    {48,65535,9u,true,"/soc/rsc@17a00000/drv@2/rpmh-regulator-cxlvl/regulator-pm-v8-s8-mmcx-sup-level",sizeof("/soc/rsc@17a00000/drv@2/rpmh-regulator-cxlvl/regulator-pm-v8-s8-mmcx-sup-level"),nullptr,false}
};
constexpr Core group1[]={
    {16,65535,9u,true,"/soc/rsc@17a00000/drv@2/rpmh-regulator-mxlvl/regulator-pm-v8-s3-level",sizeof("/soc/rsc@17a00000/drv@2/rpmh-regulator-mxlvl/regulator-pm-v8-s3-level"),nullptr,true},
    {16,65535,9u,true,"/soc/rsc@17a00000/drv@2/rpmh-regulator-mxlvl/regulator-pm-v8-s3-level-ao",sizeof("/soc/rsc@17a00000/drv@2/rpmh-regulator-mxlvl/regulator-pm-v8-s3-level-ao"),nullptr,false}
};
constexpr Core group2[]={
    {16,65535,9u,true,"/soc/rsc@17a00000/drv@2/rpmh-regulator-mxclvl/regulator-pm-v6d-s3-level",sizeof("/soc/rsc@17a00000/drv@2/rpmh-regulator-mxclvl/regulator-pm-v6d-s3-level"),nullptr,true},
    {16,65535,9u,true,"/soc/rsc@17a00000/drv@2/rpmh-regulator-mxclvl/regulator-pm-v6d-s3-level-ao",sizeof("/soc/rsc@17a00000/drv@2/rpmh-regulator-mxclvl/regulator-pm-v6d-s3-level-ao"),nullptr,false},
    {48,65535,9u,true,"/soc/rsc@17a00000/drv@2/rpmh-regulator-mxclvl/regulator-pm-v6d-s3-mmcx-voter-level",sizeof("/soc/rsc@17a00000/drv@2/rpmh-regulator-mxclvl/regulator-pm-v6d-s3-mmcx-voter-level"),"/soc/rsc@17a00000/drv@2/rpmh-regulator-mmcxlvl/regulator-pm-v8-s1-level",false},
    {48,65535,9u,true,"/soc/rsc@17a00000/drv@2/rpmh-regulator-mxclvl/regulator-pm-v6d-s3-gfx-voter-level",sizeof("/soc/rsc@17a00000/drv@2/rpmh-regulator-mxclvl/regulator-pm-v6d-s3-gfx-voter-level"),"/soc/rsc@17a00000/drv@2/rpmh-regulator-gfxlvl/regulator-pm-v6d-s5-level",false}
};
constexpr Core group3[]={
    {56,65535,9u,true,"/soc/rsc@17a00000/drv@2/rpmh-regulator-mmcxlvl/regulator-pm-v8-s1-level",sizeof("/soc/rsc@17a00000/drv@2/rpmh-regulator-mmcxlvl/regulator-pm-v8-s1-level"),"/soc/rsc@17a00000/drv@2/rpmh-regulator-cxlvl/regulator-pm-v8-s8-mmcx-sup-level",true},
    {56,65535,9u,true,"/soc/rsc@17a00000/drv@2/rpmh-regulator-mmcxlvl/regulator-pm-v8-s1-level-ao",sizeof("/soc/rsc@17a00000/drv@2/rpmh-regulator-mmcxlvl/regulator-pm-v8-s1-level-ao"),nullptr,false},
    {56,65535,9u,true,"/soc/rsc@17a00000/drv@2/rpmh-regulator-mmcxlvl/regulator-pm-v8-s1-level-so",sizeof("/soc/rsc@17a00000/drv@2/rpmh-regulator-mmcxlvl/regulator-pm-v8-s1-level-so"),nullptr,false}
};
constexpr Core group4[]={
    {16,65535,9u,true,"/soc/rsc@17a00000/drv@2/rpmh-regulator-gfxlvl/regulator-pm-v6d-s5-level",sizeof("/soc/rsc@17a00000/drv@2/rpmh-regulator-gfxlvl/regulator-pm-v6d-s5-level"),nullptr,false}
};
constexpr const Core *groups[]={group0,group1,group2,group3,group4};
constexpr size_t counts[]={3,2,4,3,1};
constexpr size_t group_count=sizeof(groups)/sizeof(groups[0]);
}
