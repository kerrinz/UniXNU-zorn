/* SPDX-License-Identifier: GPL-2.0-only */
#pragma once
#ifndef ZORN_GEN7_QDSS_STM_ENABLED
#error "The private native clock component requires an explicit QDSS STM build choice"
#endif
static_assert(ZORN_GEN7_QDSS_STM_ENABLED==0 || ZORN_GEN7_QDSS_STM_ENABLED==1,"Explicit boolean native build feature");
namespace ZornGen7ClockBuild26 {
constexpr bool qdss_stm_enabled=ZORN_GEN7_QDSS_STM_ENABLED!=0;
}
