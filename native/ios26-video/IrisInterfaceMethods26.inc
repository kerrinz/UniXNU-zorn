/* SPDX-License-Identifier: GPL-2.0-only */
IOReturn prepareIrisInterface26();
// Runtime enables the two rail floors. The GCC AHB interface stays on.
// An uncertain step retains all prior resources; no automatic rollback.
IOReturn enableIrisInterface26(int32_t &sourceError);
// Normal one-epoch release only, after the caller proves child clocks and
// VPU/DMA are quiescent. This entry does not establish that proof itself.
IOReturn disableIrisInterfaceAfterQuiescence26(int32_t &sourceError);
