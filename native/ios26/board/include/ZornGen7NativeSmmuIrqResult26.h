// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include <stdint.h>
#include <IOKit/IOReturn.h>
struct ZornGen7NativeSmmuControlResult26 {
    bool attempted=false,cr0_before_returned=false,gfsr_returned=false,active_controller=false;
    uint32_t cr0_before=0,gfsr=0,cr0_readback=0,sync_status=0,sync_reads=0;
    bool sync_write_returned=false,cr0_write_returned=false,cr0_readback_returned=false;
    bool arm_returned=false,complete=false;int32_t last_io_raw=0;IOReturn arm_raw=kIOReturnNotReady;
};

#include "ZornGicSpiObservation26.h"
struct ZornGen7NativeSmmuIrqResult26 {
    bool io_bound=false,attach_returned=false,registered_masked=false;
    int32_t attach_raw=0;uint32_t intid=0,source=0;
    ZornGicSpiObservation26 gic{};
    bool cfg_before_returned=false,cfg_write_returned=false,cfg_after_returned=false;
    uint32_t cfg_before=0,cfg_after=0;
    ZornGen7NativeSmmuControlResult26 control{};

};
