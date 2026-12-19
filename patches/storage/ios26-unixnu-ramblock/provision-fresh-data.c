/* SPDX-License-Identifier: BSD-2-Clause-Patent */
/* Offline fresh HFSX seed provisioning through the public libdmg-hfsplus API. */
#include "common.h"
#include "abstractfile.h"
#include "hfs/hfslib.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

char endianness;
static unsigned writes;
static int refuse_write(io_func *io, off_t at, size_t count, void *buffer)
{ (void)io; (void)at; (void)count; (void)buffer; ++writes; return FALSE; }

static HFSPlusCatalogRecord *lookup(Volume *v, const char *path)
{ return getRecordFromPath3(path, v, NULL, NULL, TRUE, FALSE, kHFSRootFolderID); }

static int apply(Volume *v, char **f, int verify)
{
    const char type = f[0][0];
    const unsigned mode = strtoul(f[1], NULL, 8);
    const unsigned uid = strtoul(f[2], NULL, 10), gid = strtoul(f[3], NULL, 10);
    const char *path = f[4];
    if (strlen(f[0]) != 1 || !strchr("dfl", type) || path[0] != '/' ||
        strstr(path, "/../") || strstr(path, "/./") || strstr(path, "//") ||
        (strlen(path) >= 3 && !strcmp(path + strlen(path) - 3, "/..")) || mode > 07777)
        return 0;
    HFSPlusCatalogRecord *record = lookup(v, path);
    if (!verify) {
        if (type == 'd') {
            if (record && record->recordType != kHFSPlusFolderRecord) { free(record); return 0; }
            if (!record && !newFolder(path, v)) return 0;
        } else {
            if (record) { free(record); return 0; }
            if (type == 'l') {
                if (!makeSymlink(path, f[5], v)) return 0;
            } else {
                FILE *input = fopen(f[5], "rb");
                if (!input) return 0;
                AbstractFile *source = createAbstractFileFromFile(input);
                if (!source || !add_hfs(v, source, path)) return 0;
            }
        }
        free(record);
        record = lookup(v, path);
        if (!record) return 0;
        HFSPlusBSDInfo *info = type == 'd' ? &((HFSPlusCatalogFolder *)record)->permissions : &((HFSPlusCatalogFile *)record)->permissions;
        info->ownerID = uid; info->groupID = gid;
        info->fileMode = (info->fileMode & S_IFMT) | mode;
        updateCatalog(v, record);
        free(record);
        record = lookup(v, path);
    }
    if (!record) return 0;
    int ok = (type == 'd') ? record->recordType == kHFSPlusFolderRecord : record->recordType == kHFSPlusFileRecord;
    if (!ok) { free(record); return 0; }
    HFSPlusBSDInfo info = type == 'd' ? ((HFSPlusCatalogFolder *)record)->permissions : ((HFSPlusCatalogFile *)record)->permissions;
    ok = info.ownerID == uid && info.groupID == gid && (info.fileMode & 07777) == mode &&
         (type == 'd' ? S_ISDIR(info.fileMode) : type == 'l' ? S_ISLNK(info.fileMode) : S_ISREG(info.fileMode));
    if (ok && type != 'd') {
        HFSPlusCatalogFile *file = (HFSPlusCatalogFile *)record;
        FILE *source = type == 'f' ? fopen(f[5], "rb") : NULL;
        struct stat st;
        size_t size = strlen(f[5]);
        if (type == 'f') {
            ok = source && !fstat(fileno(source), &st) && S_ISREG(st.st_mode) && st.st_size <= 4*1024*1024;
            if (ok) size = st.st_size;
        }
        ok = ok && file->dataFork.logicalSize == size;
        if (ok && size) {
            unsigned char *expected = malloc(size), *actual = malloc(size);
            io_func *data = openRawFile(file->fileID, &file->dataFork, record, v);
            ok = expected && actual && data;
            if (ok) {
                if (source) ok = fread(expected, 1, size, source) == size;
                else memcpy(expected, f[5], size);
                ok = ok && READ(data, 0, size, actual) && !memcmp(expected, actual, size);
            }
            if (data) CLOSE(data);
            free(expected); free(actual);
        }
        if (source) fclose(source);
    }
    free(record);
    return ok;
}

int main(int argc, char **argv)
{
    struct stat st;
    if (argc != 3 || (strcmp(argv[2], "apply") && strcmp(argv[2], "verify")) ||
        lstat(argv[1], &st) || !S_ISREG(st.st_mode) || st.st_nlink != 1 ||
        st.st_size < (1LL << 30) || st.st_size > (4LL << 30) || st.st_size % (1LL << 30)) return 2;
    int verify = !strcmp(argv[2], "verify");
    const unsigned short marker = 1;
    endianness = *(const unsigned char *)&marker ? IS_LITTLE_ENDIAN : IS_BIG_ENDIAN;
    hfs_setsilence(1);
    io_func *image = verify ? openFlatFileRO(argv[1]) : openFlatFile(argv[1]);
    if (!image) return 3;
    if (verify) image->write = refuse_write;
    Volume *v = openVolume(image);
    int ok = v && v->volumeHeader->signature == 0x4858 && v->volumeHeader->version == 5 &&
             (uint64_t)v->volumeHeader->totalBlocks * v->volumeHeader->blockSize == (uint64_t)st.st_size &&
             (v->volumeHeader->attributes & (1u << 8));
    char line[4096]; unsigned count = 0;
    while (ok && fgets(line, sizeof(line), stdin)) {
        char *nl = strchr(line, '\n'), *f[6], *cursor = line;
        if (!nl) { ok = 0; break; }
        *nl = 0;
        for (unsigned i = 0; i < 6; ++i) f[i] = strsep(&cursor, "\t");
        ok = !cursor && f[5] && apply(v, f, verify);
        if (!ok) fprintf(stderr, "Data seed entry failed: %u %s\n", count, f[4] ? f[4] : "?");
        ++count;
    }
    const char *forbidden[] = {"/keybags/persona.kb", "/keybags/usersession.kb", "/keybags/systembag.kb"};
    for (unsigned i = 0; ok && i < sizeof(forbidden)/sizeof(*forbidden); ++i) {
        HFSPlusCatalogRecord *record = lookup(v, forbidden[i]);
        if (record) { ok = 0; free(record); }
    }
    if (v) closeVolume(v);
    CLOSE(image);
    if (!ok || writes || ferror(stdin) || count < 200) return 4;
    printf("verified %u fresh Data entries; no persona/keybag records; writes refused=%u\n", count, writes);
    return 0;
}
