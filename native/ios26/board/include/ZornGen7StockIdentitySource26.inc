/* SPDX-License-Identifier: GPL-2.0-only */
namespace ZornGen7StockSource26 {
constexpr uint8_t fdtDigest[]={140,55,18,216,133,10,62,186,12,83,210,102,234,150,38,143,59,144,137,117,202,190,158,134,107,207,153,29,188,200,56,42};
constexpr struct {uint32_t physical;size_t bytes;} regions[]={{0x221c2000u,0x2000u},{0x81d00000u,0x200000u},{0x1f40000u,0x20000u}};
constexpr size_t lockOffset=0x3000u;
constexpr size_t fuseWordOffset=0x98u;
constexpr unsigned fuseShift=28,fuseBits=3;
struct Bin {uint32_t suffix;bool hasSpeed;uint32_t speed;const uint32_t *skus;size_t skuCount;};
constexpr uint32_t sku0[]={0x3u};
constexpr uint32_t sku1[]={0x3u,0x100f1u,0x200f1u,0x100f2u};
constexpr uint32_t sku2[]={0x1u};
constexpr uint32_t sku3[]={0x0u};
constexpr Bin bins[]={{0u,true,4u,sku0,1u},{1u,false,0u,sku1,4u},{2u,false,0u,sku2,1u},{3u,false,0u,sku3,1u}};
}
