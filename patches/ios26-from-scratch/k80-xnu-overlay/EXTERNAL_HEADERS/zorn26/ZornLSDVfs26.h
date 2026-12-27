#ifndef ZORN_LSD_VFS_26_H
#define ZORN_LSD_VFS_26_H
#include <stdint.h>

enum {
    ZornLSDVfsBudget26 = 512,
    ZornLSDVfsGroups26 = 3,
    ZornLSDVfsStat26 = 4,
};

typedef struct {
    uint32_t pid;
    uint16_t reserved;
    uint16_t copy_errors;
    uint32_t unclassified;
    // Lower half: count. Upper half: five operation and eight outcome bits.
    uint32_t group[ZornLSDVfsGroups26];
    char db_enoent_suffix[32];
} ZornLSDVfs26;

#ifdef __cplusplus
extern "C" {
#endif
void zorn26_lsd_vfs_snapshot(ZornLSDVfs26 *out);
#ifdef __cplusplus
}
#endif
#endif
