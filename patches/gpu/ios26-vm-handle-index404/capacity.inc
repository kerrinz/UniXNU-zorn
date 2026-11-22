void exerciseCapacity()
{
    constexpr uint64_t count = ZornGen7DirectVm26MaxObjects;
    ZornGen7DirectVm26 vm;
    assert(vm.handle_index_.allocate());
    NativeAdrenoMemory memory;
    for (uint64_t handle = 1; handle <= count; ++handle)
        assert(!vm.placement(&memory,handle,handle * 4096,3,0,0,nullptr));

    size_t linearVisits = 0;
    size_t maximumProbes = 0;
    indexProbes = 0;
    for (uint64_t handle = 1; handle <= count; ++handle) {
        vm.mappings_.visits = 0;
        const auto *expected = vm.findLinear(handle);
        linearVisits += vm.mappings_.visits;
        const size_t before = indexProbes;
        assert(expected && vm.find(handle)==expected);
        const auto probes = indexProbes - before;
        if (probes > maximumProbes) maximumProbes = probes;
    }
    std::printf("full namespace: %zu linear records, %zu index probes, max=%zu\n",
                linearVisits,indexProbes,maximumProbes);
    std::fflush(stdout);
    assert(linearVisits==count*(count+1)/2+2*count && maximumProbes<16);

    for (uint64_t handle = 1; handle <= count; handle += 2) {
        assert(!vm.retire(handle) && !vm.find(handle));
    }
    for (uint64_t handle = 2; handle <= count; handle += 2) {
        const auto *mapping=vm.find(handle);
        assert(mapping && mapping->iova==handle*4096);
    }
    const uint64_t reused = UINT64_MAX - count;
    for (uint64_t slot = 0; slot < count/2; ++slot)
        assert(!vm.placement(&memory,reused+slot,slot*4096,3,0,0,nullptr));
    for (uint64_t slot = 0; slot < count/2; ++slot) {
        const auto *mapping=vm.find(reused+slot);
        assert(mapping && mapping->iova==slot*4096);
        assert(!vm.retire(reused+slot));
    }
    for (uint64_t handle = 2; handle <= count; handle += 2)
        assert(!vm.retire(handle));
    assert(!vm.objects_ && !vm.find(0) && !vm.find(count) && !vm.find(reused));
}
