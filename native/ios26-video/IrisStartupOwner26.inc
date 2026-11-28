/* SPDX-License-Identifier: GPL-2.0-only */
void ZornGen7DarwinBoardOwner::scheduleIrisProbeLocked26()
{
    auto &s = *storage_;
    if (!IORecursiveLockHaveLock(s.gates.startup) || !s.iris_interface.provider_bound ||
        !s.native_cx_root || !s.iris_resources.treeOwner || s.iris_resources.startupAttempted)
        return;
    s.iris_resources.startupAttempted = true;
    irisProbeReport26.enter("thread-start");
    retain();
    thread_t thread = THREAD_NULL;
    const auto started = kernel_thread_start([](void *context, wait_result_t) {
        auto *board = static_cast<ZornGen7DarwinBoardOwner *>(context);
        auto &s = *board->storage_;
        const char *stage = "resources";
        int32_t sourceError = INT32_MIN;
        // The resource method serializes with the publishing callback. Both
        // tree references live in board-owned retained dependency storage.
#ifdef KERNEL
        IOReturn status = kIOReturnNotReady;
        for (unsigned attempt = 0; attempt < 100; ++attempt) {
            status = board->probeIrisBeforeFirmware26(*s.native_cx_root, *s.iris_resources.treeOwner,
                stage, sourceError);
            if (status != kIOReturnNotReady || strcmp(stage, "resources") != 0 || sourceError != -2) break;
            IOSleep(10);
        }
#else
        auto status = board->probeIrisBeforeFirmware26(*s.native_cx_root, *s.iris_resources.treeOwner,
            stage, sourceError);
#endif
        irisProbeReport26.finish(stage, static_cast<uint32_t>(status), sourceError);
        IOLog("zorn iris probe %s status=0x%x source=%d\n", stage, static_cast<unsigned>(status), sourceError);
        board->release();
        (void)thread_terminate(current_thread());
    }, this, &thread);
    if (started != KERN_SUCCESS) {
        irisProbeReport26.finish("thread-start", static_cast<uint32_t>(started), INT32_MIN);
        release();
        IOLog("zorn iris probe thread start failed %d\n", started);
        return;
    }
    thread_deallocate(thread);
}
