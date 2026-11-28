/* SPDX-License-Identifier: GPL-2.0-only */
IOReturn prepareIrisRcgClocks26();
// Registers the actual DT sleep fixed clock and its simple provider first.
// Requires both registered PLL parents, RPMh parents and the held interface
// power lease. Does not publish a partial VIDEOCC provider.
IOReturn registerIrisRcgClocks26(int32_t &sourceError, int32_t *stepOut=nullptr);
