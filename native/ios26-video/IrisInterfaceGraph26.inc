/* SPDX-License-Identifier: GPL-2.0-only */
// Included in constructOwnedNativeGmuClockGraph under its actual startup gate.
// Reuse its owned GCC map and native controller. No new mapping or enable.
auto graph=s.owned_native_clock_graph->graph;
OSSharedPtr<IORegistryEntry> vidc(IORegistryEntry::fromPath("/vidc", gIODTPlane), OSNoRetain);
auto matches = [&](const char *key, const char *expected, size_t bytes) {
    if (!vidc) return false;
    OSSharedPtr<OSObject> property(vidc->copyProperty(key), OSNoRetain);
    auto *data = OSDynamicCast(OSData, property.get());
    return data && data->getLength() == bytes && data->getBytesNoCopy() &&
        memcmp(data->getBytesNoCopy(), expected, bytes) == 0;
};
constexpr char compatible[] = "qcom,sm8650-vidc-v2";
if (matches("compatible", compatible, sizeof(compatible)) && matches("status", "okay", sizeof("okay"))) {
    auto &iface=s.iris_interface;
    if(iface.provider_bound || !s.owned_controllers[0] || !s.clock_provider_devices[0] ||
       s.clock_provider_devices[0]->pm_vars ||
       !s.owned_gcc.mapped || s.owned_gcc.source_word_origin || s.owned_gcc.bytes<0x3201cu)
        IOLog("zorn iris probe video interface unavailable before GPU clock registration\n");
    else {
        iface.atomic={s.owned_gcc,ZornGen7Clock::GccGpuBranchSource::MiCodeD9e81e6VideoAxi0};
        iface.provider.controller=s.owned_gcc;iface.provider.atomic.gcc=&iface.atomic;
        // clk_branch2_ops still calls clk_prepare/unprepare/pre/post_change_regmap.
        // The source descriptor's VDD storage is genuinely zero-initialized; its
        // NULL rate_max branch is executed by the existing native implementation.
        iface.vdd={s.gates.clock_prepare,nullptr,&iface.rate_max,0,&iface.rate_count,&iface.level,
            nullptr,0,&iface.class_count,&iface.primary};
        iface.rate_hooks={iface.vdd,nullptr,nullptr,nullptr,0,&iface.primary};
        iface.provider.vdd=&iface.vdd;iface.provider.rate_hooks=&iface.rate_hooks;
        iface.provider_bound=true;graph.video_axi=&iface.provider;
    }
}
s.owned_native_graph=s.clocks->materializeGmuGraph(graph,*this);
