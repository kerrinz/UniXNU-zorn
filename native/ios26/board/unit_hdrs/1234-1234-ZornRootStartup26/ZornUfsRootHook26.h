// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
// Private source hook for the actual IOFindBSDRoot call site, after its md
// name/index validation and before mdevlookup. No runtime installs this source.
// It invokes only a matching explicitly staged, permanently pinned owner;
// absent/mismatched input performs no initialization or registration. The
// existing caller retains its own root lookup/failure behavior.
#ifdef __cplusplus
extern "C" {
#endif
void zorn_ufs_root_attach26(int actualParsedMdevIndex);
#ifdef __cplusplus
}
#endif
