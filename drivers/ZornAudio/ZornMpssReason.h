// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
namespace ZornMpss {
// Input is lower-case, bounded and NUL terminated. Keep only conventional
// firmware source basenames. No paths, arguments, numbers or raw messages.
inline bool sourceName(const char *s, char (&name)[40]) {
    name[0] = 0;
    for (unsigned i = 0; s[i];) {
        unsigned start = i;
        while ((s[i] >= 'a' && s[i] <= 'z') || s[i] == '_') ++i;
        if (i-start >= 2 && i-start <= 34 && s[i] == '.' &&
            (!start || s[start-1] == '/' || s[start-1] == '\\' ||
             s[start-1] == ' ' || s[start-1] == ':')) {
            unsigned end = i+1;
            if (s[end] == 'c' || s[end] == 'h') {
                if (s[end++] == 'c' && s[end] == 'p' && s[end+1] == 'p') end += 2;
                if (!s[end] || s[end] == ':' || s[end] == ' ' || s[end] == '(') {
                    for (unsigned j = start; j < end; ++j) name[j-start] = s[j];
                    name[end-start] = 0;
                    return true;
                }
            }
        }
        if (s[i]) ++i;
    }
    return false;
}
}
