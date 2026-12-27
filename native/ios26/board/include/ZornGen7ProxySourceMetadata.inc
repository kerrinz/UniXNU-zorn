/* SPDX-License-Identifier: GPL-2.0-only */
namespace ZornGen7ProxySourceMetadata {
struct Proxy {const char *parent;size_t parent_bytes;int32_t min_value,max_value;bool enable;};
constexpr Proxy proxies[]={
    {"/soc/rsc@17a00000/drv@2/rpmh-regulator-cxlvl",sizeof("/soc/rsc@17a00000/drv@2/rpmh-regulator-cxlvl"),384,65535,true},
    {"/soc/rsc@17a00000/drv@2/rpmh-regulator-mxlvl",sizeof("/soc/rsc@17a00000/drv@2/rpmh-regulator-mxlvl"),384,65535,true},
    {"/soc/rsc@17a00000/drv@2/rpmh-regulator-mxclvl",sizeof("/soc/rsc@17a00000/drv@2/rpmh-regulator-mxclvl"),384,65535,true}
};
}
