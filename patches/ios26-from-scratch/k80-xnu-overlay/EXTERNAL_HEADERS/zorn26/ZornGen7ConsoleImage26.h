/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#pragma once
#include <stdint.h>
#include <stddef.h>
// Scalar operations only; no address, mapping, pixel buffer or hardware grant.
static inline uint32_t zornConsoleBgra26(uint32_t rgba)
{return (rgba & 0xff00ff00u) | ((rgba & 0xffu) << 16) | ((rgba >> 16) & 0xffu);}
static inline bool zornConsoleExtent26(uint64_t width,uint64_t height,uint64_t row,uint64_t length,uint64_t &span)
{
    if(width<32 || height<32 || width>UINT32_MAX || height>UINT32_MAX || row>UINT32_MAX ||
       row<width*4 || (row&3u) || height>UINT64_MAX/row)return false;
    const uint64_t full=height*row;
    if(length && full>length)return false;
    span=31*row+128;return span<=full;
}
