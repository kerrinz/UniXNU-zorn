/* SPDX-License-Identifier: GPL-2.0-only */
#pragma once
#include <stdint.h>
namespace ZornGen7Clock {
// MiCode d9e81e6: NULL divider table, shift0, width4, flags0, and
// CLK_SET_RATE_PARENT. These are source identities, not observed rates.
enum class ReadOnlyDividerSource : uint32_t {
    Unknown,MiCodeD9e81e6GpuHub,MiCodeD9e81e6VideoMvs0,
    MiCodeD9e81e6VideoMvs0c,MiCodeD9e81e6VideoMvs1,MiCodeD9e81e6VideoMvs1c
};
constexpr uint32_t readOnlyDividerByte(ReadOnlyDividerSource source)
{
    switch(source) {
    case ReadOnlyDividerSource::MiCodeD9e81e6GpuHub:return 0x942cu;
    case ReadOnlyDividerSource::MiCodeD9e81e6VideoMvs0:return 0x80c4u;
    case ReadOnlyDividerSource::MiCodeD9e81e6VideoMvs0c:return 0x8070u;
    case ReadOnlyDividerSource::MiCodeD9e81e6VideoMvs1:return 0x80ecu;
    case ReadOnlyDividerSource::MiCodeD9e81e6VideoMvs1c:return 0x809cu;
    default:return UINT32_MAX;
    }
}
constexpr const char *readOnlyDividerName(ReadOnlyDividerSource source)
{
    switch(source) {
    case ReadOnlyDividerSource::MiCodeD9e81e6GpuHub:return "gpu_cc_hub_div_clk_src";
    case ReadOnlyDividerSource::MiCodeD9e81e6VideoMvs0:return "video_cc_mvs0_div_clk_src";
    case ReadOnlyDividerSource::MiCodeD9e81e6VideoMvs0c:return "video_cc_mvs0c_div2_div_clk_src";
    case ReadOnlyDividerSource::MiCodeD9e81e6VideoMvs1:return "video_cc_mvs1_div_clk_src";
    case ReadOnlyDividerSource::MiCodeD9e81e6VideoMvs1c:return "video_cc_mvs1c_div2_div_clk_src";
    default:return nullptr;
    }
}
}
