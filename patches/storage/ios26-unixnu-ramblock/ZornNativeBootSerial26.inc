// SPDX-License-Identifier: BSD-2-Clause-Patent
// Two independent 3072-byte CDC slots after the existing GPU callback gates.
extern "C" unsigned zorn26_native_boot_output_packet(char *,unsigned,unsigned,unsigned);
static unsigned zorn26_native_boot_serial(char *line,unsigned cap,unsigned slot,
    const char *tag,const char *brightness,unsigned part)
{
    if (!line || cap<3072 || !tag || strlen(tag)!=32 || part>1) return 0;
    int n=snprintf(line,cap,"K80 NBOOT26B %u %s %u\r\n",slot,tag,part);
    if (n<=0 || unsigned(n)>=cap) return 0;
    unsigned used=unsigned(n);
    if (brightness) {
        const unsigned bytes=unsigned(strlen(brightness));
        if (bytes>=cap-used) return 0;
        memcpy(line+used,brightness,bytes);
        used+=bytes;
    }
    const unsigned bytes=zorn26_native_boot_output_packet(line+used,cap-used-64,slot,part);
    if (!bytes) return 0;
    used+=bytes;
    uint32_t hash=2166136261u;
    for (unsigned i=0;i<used;++i) hash=(hash^uint8_t(line[i]))*16777619u;
    n=snprintf(line+used,cap-used,"K80 NEND26B %u %u %08x\r\n",slot,used,hash);
    if (n<=0 || unsigned(n)>=cap-used) return 0;
    return used+unsigned(n);
}
