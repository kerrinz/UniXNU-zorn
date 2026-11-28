/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#pragma once
/* Decode one complete line of the houji registrar. No app path is exported.
 * Per app: 1 placeholder, 2 valid system path, 4 valid Data container, 8 other.
 * Nibbles: Calculator (low), Weather, Settings. Bit 12: registrar finished. */
static unsigned
zorn_registrar_line(const char *text)
{
    const char *p = text;
    if (*p < '0' || *p > '9') return 0;
    while (*p >= '0' && *p <= '9') ++p;
    if (*p++ != '.') return 0;
    for (unsigned i = 0; i < 3; ++i)
        if (*p < '0' || *p++ > '9') return 0;
    if (!strncmp(p, " FINISHED registered=", 21)) return 1u << 12;
    if (strncmp(p, " APP ", 5)) return 0;
    p += 5;
    static const char *const ids[] = {"com.apple.calculator ", "com.apple.weather ", "com.apple.Preferences "};
    static const char *const apps[] = {"Calculator.app", "Weather.app", "Preferences.app"};
    for (unsigned i = 0; i < 3; ++i) {
        const size_t n = strlen(ids[i]);
        if (strncmp(p, ids[i], n)) continue;
        p += n;
        if (strncmp(p, "registered=", 11) || (p[11] != '0' && p[11] != '1')) return 0;
        const int system = p[11] == '1';
        p += 12;
        if (strncmp(p, " valid=", 7) || (p[7] != '0' && p[7] != '1')) return 0;
        const int valid = p[7] == '1';
        p += 8;
        if (strncmp(p, " path=", 6)) return 0;
        p += 6;
        unsigned outcome = 8;
        const char placeholder[] = "/System/Library/AppPlaceholders/";
        if (!strncmp(p, placeholder, sizeof(placeholder)-1) && !strcmp(p+sizeof(placeholder)-1, apps[i]))
            outcome = 1;
        else if (valid && system && !strncmp(p, "/Applications/", 14) && !strcmp(p+14, apps[i]))
            outcome = 2;
        else if (valid) {
            const char container[] = "/var/containers/Bundle/Application/";
            if (!strncmp(p, "/private/", 9)) p += 8;
            if (!strncmp(p, container, sizeof(container)-1)) {
                p += sizeof(container)-1;
                if (strlen(p) == 37+strlen(apps[i]) && p[36] == '/' && !strcmp(p+37, apps[i])) {
                    outcome = 4;
                    for (unsigned j = 0; j < 36; ++j) {
                        char c = p[j];
                        if ((j == 8 || j == 13 || j == 18 || j == 23) ? c != '-' :
                            !((c >= '0' && c <= '9') || (c >= 'A' && c <= 'F') || (c >= 'a' && c <= 'f')))
                            outcome = 8;
                    }
                }
            }
        }
        return outcome << (4*i);
    }
    return 0;
}

static const char *
zorn_log_field(const char *line, const char *field)
{
    const size_t n = strlen(field), length = strlen(line);
    if (length < n) return NULL;
    for (size_t i = 0; i <= length - n; ++i)
        if (line[i] == field[0] && !memcmp(line + i, field, n)) return line + i;
    return NULL;
}

/* Evidence emitted by the original installer's own text logger. */
static unsigned
zorn_installer_line(const char *line)
{
    const char *scan = zorn_log_field(line, "]: Scanned ");
    if (zorn_log_field(line, "MIFilesystemScanner ") && scan) {
        const char *count = scan + strlen("]: Scanned ");
        const char *end = count;
        while (*end >= '0' && *end <= '9') ++end;
        if (end != count && !strcmp(end, " items in container type 1"))
            return (end == count + 1 && *count == '0') ? 0x01 : 0x02;
    }
    if (zorn_log_field(line, "MIIsBuildUpgrade: Current build version ") &&
        zorn_log_field(line, "; skipping upgrade")) return 0x04;
    if (zorn_log_field(line, "MIIsBuildUpgrade: Did not find last build info;")) return 0x08;
    if (zorn_log_field(line, "MISystemAppMigrationState init]: System App Migration is complete.")) return 0x10;
    if (zorn_log_field(line, "MIClientConnection systemAppMigratorHasCompleted:]: Get SystemAppMigrator complete"))
        return 0x20;
    return 0;
}

/* Each byte describes messages from installcoordinationd for one stock app.
 * A startup message proves that the stderr transport is running even if the
 * two apps never appear. These are log observations, not install results. */
static unsigned
zorn_coordinator_line(const char *text)
{
    unsigned result = 1u << 16;
    for (unsigned i = 0; i < 2; ++i) {
        const char *identifier = i ? "com.apple.weather" : "com.apple.calculator";
        const char *match = zorn_log_field(text, identifier);
        if (!match) continue;
        char next = match[strlen(identifier)];
        if ((next >= 'a' && next <= 'z') || (next >= 'A' && next <= 'Z') ||
            (next >= '0' && next <= '9') || next == '.' || next == '-' || next == '_') continue;
        unsigned flags = 1;
        if (zorn_log_field(text, "_onQueue_setAppRemovabilityForSystemAppPlaceholder:")) flags |= 2;
        if (zorn_log_field(text, "MIInstallerErrorDomain Code=191 ")) flags |= 4;
        if (zorn_log_field(text, "IXErrorDomain Code=56 ")) flags |= 8;
        if (zorn_log_field(text, "migrationpluginwrapper")) flags |= 16;
        if (zorn_log_field(text, "IXCoordinatorIntent")) flags |= 32;
        if (zorn_log_field(text, "Error Domain=") && !(flags & (4|8))) flags |= 64;
        result |= flags << (8*i);
    }
    return result;
}
