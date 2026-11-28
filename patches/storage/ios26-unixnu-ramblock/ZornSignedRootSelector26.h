/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#pragma once

#include <stdbool.h>
#include <pexpert/pexpert.h>

// The installed UFS root uses mdev, but native boot must not select RAM boot tasks.
static inline bool
zorn26_signed_root_selected(void)
{
    char name[5] = {0};
    return !PE_parse_boot_argn("rd", 0, 0) &&
        PE_parse_boot_arg_str("rootdev", name, sizeof(name)) &&
        name[0] == 'm' && name[1] == 'd' && name[2] == '0' && name[3] == '\0';
}
