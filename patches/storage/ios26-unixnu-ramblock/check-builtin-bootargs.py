#!/usr/bin/env python3
"""Exercise the real native parser and exact K80 menu compaction on the host."""
import argparse
from pathlib import Path
import runpy
import subprocess
import tempfile

HERE = Path(__file__).resolve().parent
api = runpy.run_path(str(HERE / 'builtin-bootargs.py'))
parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('--source', type=Path, required=True)
args = parser.parse_args()
with tempfile.TemporaryDirectory(prefix='k80-bootargs-') as temporary:
    out = Path(temporary)
    generated = out / 'bootargs.c'
    api['patch_source'](args.source.resolve(), generated)
    body = generated.read_text().split('boolean_t\nPE_imgsrc_mount_supported()')[0]
    body = body.replace('#include <pexpert/pexpert.h>', '''#include <stdbool.h>
#include <stdint.h>
#include <string.h>
#include <assert.h>
typedef bool boolean_t;
#define TRUE true
#define FALSE false
static char command_line[1200];
char *PE_boot_args(void) { return command_line; }
''').replace('#include <pexpert/device_tree.h>', '')
    body += r'''
int main(void) {
    const char *keys[] = {"houji_native_root", "zorn26_root", "zorn26_installed_root_trial"};
    for (unsigned i = 0; i < 3; ++i) {
        int value = 9;
        assert(PE_parse_boot_argn(keys[i], &value, sizeof(value)) && value == 1);
    }
    strcpy(command_line, "zorn26_root=0 zorn26_trial_seconds=300 zorn_wdt=1 sb_wallpaper=0 keepsyms=1");
    int value = 9;
    assert(PE_parse_boot_argn("zorn26_root", &value, sizeof(value)) && value == 0);
    assert(PE_parse_boot_argn("zorn26_trial_seconds", &value, sizeof(value)) && value == 300);
    assert(PE_parse_boot_argn("zorn_wdt", &value, sizeof(value)) && value == 1);
    assert(PE_parse_boot_argn("sb_wallpaper", &value, sizeof(value)) && value == 0);
    assert(PE_parse_boot_argn("keepsyms", &value, sizeof(value)) && value == 1);
    char text[8] = {0};
    assert(PE_parse_boot_arg_str("zorn26_root", text, sizeof(text)) && !strcmp(text, "0"));
    assert(PE_parse_boot_arg_str("houji_native_root", text, sizeof(text)) && !strcmp(text, "1"));
    value = 42;
    assert(!PE_parse_boot_argn("zorn26_data_reset", &value, sizeof(value)) && value == 42);
    strcpy(command_line, "zorn26_root_suffix=7");
    assert(PE_parse_boot_argn("zorn26_root", &value, sizeof(value)) && value == 1);
    strcpy(command_line, "zorn26_root=9");
    assert(PE_parse_boot_argn("zorn26_root", &value, sizeof(value)) && value == 9);
    return 0;
}
'''
    test = out / 'test.c'
    test.write_text(body)
    executable = out / 'test'
    subprocess.run(['xcrun', 'clang', '-std=gnu17', '-Wall', '-Wextra', '-Werror',
                    '-Wno-unused-function', '-fsanitize=address,undefined', '-g',
                    test, '-o', executable], check=True)
    subprocess.run([executable], check=True)

retained = 'rootdev=md0 zorn_wdt=1 zorn26_trial_seconds=300 sb_wallpaper=0 keepsyms=1'
source = retained + ' ' + api['ARGUMENTS']
assert api['compact'](source) == retained
for invalid in (retained, source + ' zorn26_root=1', source.replace('zorn26_root=1', 'zorn26_root=0')):
    try:
        api['compact'](invalid)
    except ValueError:
        pass
    else:
        raise AssertionError('Accepted missing, duplicate, or changed board root input')
print('Native bootargs fallback, explicit override, bounds sanitizers and exact menu preservation passed')
