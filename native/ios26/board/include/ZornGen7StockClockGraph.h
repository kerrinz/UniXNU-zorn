/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef ZORN_GEN7_STOCK_CLOCK_GRAPH_H
#define ZORN_GEN7_STOCK_CLOCK_GRAPH_H
#include "ZornGen7NativeGmuClockGraph.h"
namespace ZornGen7Clock {
struct ActualStockGmuClockGraphFields {
    NativeClockHardware &registered_xo_board;
    // Actual native driver device names (RPMh,GCC,GPUCC). No Linux dev_name,
    // NULL device or generated successful name is substituted by this source.
    NativeClockRegistrationName device_names[3];
    ActualGmuClockControllerMetadata controllers[3];
    const ActualNativeClockProviderFields *physical[25];
    ZornGen7Rpmh::ActualXoCommandDbSnapshot command_db;
    ZornGen7Rpmh::NativeCommandCache &rpmh_cache;
    ZornGen7Rpmh::NativeReservation &rpmh_reservation;
    // Actual reader/storage lifetime is retained by the caller input owner.
    ZornGen7Rpmh::NativeCommandDbResourceReader *command_db_reader=nullptr;
};
struct StockGmuClockGraphResult {
    GmuClockGraphResult graph;ClockConsumerListResult list;
    bool immutable_metadata_constructed,source_clock_list_complete;
};
// Independently matched local stock source identity is not installed-DT
// attestation, physical authority or a selected board profile. The producer
// constructs private immutable native property/ancestor/specifier records only;
// unused peripheral provider references never become native clocks or success.
}
#endif
